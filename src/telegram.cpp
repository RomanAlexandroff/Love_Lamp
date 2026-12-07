#include "firmware.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "config.h"

namespace
{
constexpr const char *affectionate_messages[] = {
	"I’m thinking of you ❤️",
	"Sending you a little hug from afar 🤗",
	"You make my day brighter 💛",
	"A kiss from Rome 😘",
	"I love you, always 💕",
};

QueueHandle_t incoming_queue = nullptr;
QueueHandle_t reply_queue = nullptr;
volatile bool wifi_ready = false;
volatile bool reset_pending_updates = false;
bool previous_network_ready = false;
bool telegram_initialized = false;
uint32_t last_poll_at = 0;
uint32_t next_initial_poll_at = 0;
uint32_t next_reply_attempt_at = 0;

bool telegram_poll_updates(bool discard_pending);
void telegram_enqueue_affectionate_reply(void);
bool telegram_send_pending_reply(void);
bool telegram_make_request(
	const String &method, const String &body, String *response);
String telegram_encode_url(const String &value);

void telegram_worker(void *context)
{
	uint8_t request;

	(void)context;
	request = 0;
	while (true)
	{
		while (xQueueReceive(reply_queue, &request, 0) == pdTRUE)
		{
			telegram_enqueue_affectionate_reply();
		}

		if (!telegram_initialized && settings_has_telegram_credentials())
		{
			telegram_initialized = true;
		}
		if (wifi_ready && telegram_initialized)
		{
			if (!settings_pending_reply().isEmpty() &&
				static_cast<int32_t>(millis() - next_reply_attempt_at) >= 0)
			{
				next_reply_attempt_at = millis() + 30'000;
				if (telegram_send_pending_reply())
				{
					next_reply_attempt_at = millis();
				}
			}

			if (!settings_telegram_updates_initialized() ||
				reset_pending_updates)
			{
				if (static_cast<int32_t>(millis() - next_initial_poll_at) >= 0)
				{
					next_initial_poll_at = millis() + 30'000;
					if (telegram_poll_updates(true))
					{
						reset_pending_updates = false;
						last_poll_at = millis();
					}
				}
			}
			else if (millis() - last_poll_at >=
				lamp_config::telegram_poll_interval_ms)
			{
				last_poll_at = millis();
				if (!telegram_poll_updates(false))
				{
					reset_pending_updates = true;
				}
			}
		}
		vTaskDelay(pdMS_TO_TICKS(100));
	}
}

void telegram_enqueue_affectionate_reply(void)
{
	size_t count;
	const char *text;

	count = sizeof(affectionate_messages) / sizeof(affectionate_messages[0]);
	text = affectionate_messages[esp_random() % count];
	if (!settings_append_pending_reply(text))
	{
		diagnostics_log(diagnostic_error,
			"telegram",
			"Could not persist affectionate reply");
		return;
	}
	diagnostics_log(diagnostic_info, "telegram", "Affectionate reply queued");
}

bool telegram_send_pending_reply(void)
{
	String text;
	String body;
	String response;

	if (!telegram_initialized || WiFi.status() != WL_CONNECTED)
	{
		return (false);
	}

	text = settings_pending_reply();
	if (text.isEmpty())
	{
		return (true);
	}

	body = "chat_id=" + telegram_encode_url(settings_telegram_chat_id()) +
		"&text=" + telegram_encode_url(text);
	if (!telegram_make_request("sendMessage", body, &response))
	{
		diagnostics_log(diagnostic_warning,
			"telegram",
			"Could not send queued affectionate reply");
		return (false);
	}

	settings_clear_pending_reply();
	diagnostics_log(
		diagnostic_info, "telegram", "Queued affectionate reply sent");
	return (true);
}

bool telegram_poll_updates(bool discard_pending)
{
	String response;
	String query;
	JsonDocument document;
	DeserializationError error;
	uint32_t next_offset;
	uint32_t update_id;
	JsonArray updates;
	JsonObject update;
	JsonObject message;
	String chat_id;
	uint8_t incoming_message;
	size_t update_index;

	query = "getUpdates?limit=100&timeout=0";
	if (discard_pending)
	{
		query += "&offset=-1";
	}
	else
	{
		query += "&offset=" + String(settings_last_telegram_update_id());
	}

	if (!telegram_make_request(query, "", &response))
	{
		diagnostics_log(
			diagnostic_warning, "telegram", "Telegram API poll failed");
		return (false);
	}

	error = deserializeJson(document, response);
	if (error || !document["ok"].as<bool>() ||
		!document["result"].is<JsonArray>())
	{
		diagnostics_log(diagnostic_warning,
			"telegram",
			"Telegram returned an invalid update response");
		return (false);
	}

	next_offset = settings_last_telegram_update_id();
	updates = document["result"].as<JsonArray>();
	for (update_index = 0; update_index < updates.size(); ++update_index)
	{
		update = updates[update_index];
		update_id = update["update_id"] | 0;
		if (update_id >= next_offset)
		{
			next_offset = update_id + 1;
		}
		if (discard_pending)
		{
			continue;
		}

		message = update["message"];
		if (message.isNull())
		{
			continue;
		}
		chat_id = String(message["chat"]["id"].as<long long>());
		if (chat_id == settings_telegram_chat_id())
		{
			incoming_message = 1;
			if (xQueueSend(incoming_queue, &incoming_message, 0) != pdTRUE)
			{
				diagnostics_log(diagnostic_warning,
					"telegram",
					"Incoming-message queue is full");
			}
		}
	}

	if (next_offset > settings_last_telegram_update_id())
	{
		settings_set_last_telegram_update_id(next_offset);
	}
	if (discard_pending)
	{
		settings_set_telegram_updates_initialized(true);
	}
	return (true);
}

bool telegram_make_request(
	const String &method, const String &body, String *response)
{
	String token;
	WiFiClientSecure client;
	HTTPClient http;
	String url;
	int status;

	token = settings_telegram_token();
	if (token.isEmpty())
	{
		return (false);
	}

	client.setTimeout(10'000);
	client.setHandshakeTimeout(20);
	client.useBuiltinCACertBundle();

	url = "https://api.telegram.org/bot" + token + "/" + method;
	if (!http.begin(client, url))
	{
		return (false);
	}
	http.setTimeout(10'000);

	status = 0;
	if (body.isEmpty())
	{
		status = http.GET();
	}
	else
	{
		http.addHeader("Content-Type", "application/x-www-form-urlencoded");
		status = http.POST(body);
	}
	if (status > 0 && response != nullptr)
	{
		*response = http.getString();
	}
	http.end();
	return (status == HTTP_CODE_OK);
}

String telegram_encode_url(const String &value)
{
	String encoded;
	uint8_t character;
	size_t i;
	char escape[4];

	encoded.reserve(value.length() * 3);
	for (i = 0; i < value.length(); ++i)
	{
		character = static_cast<uint8_t>(value[i]);
		if ((character >= 'a' && character <= 'z') ||
			(character >= 'A' && character <= 'Z') ||
			(character >= '0' && character <= '9') || character == '-' ||
			character == '_' || character == '.' || character == '~')
		{
			encoded += static_cast<char>(character);
		}
		else
		{
			snprintf(escape, sizeof(escape), "%%%02X", character);
			encoded += escape;
		}
	}
	return (encoded);
}
} // namespace

bool telegram_begin(void)
{
	BaseType_t created;

	telegram_initialized = settings_has_telegram_credentials();
	incoming_queue = xQueueCreate(8, sizeof(uint8_t));
	reply_queue = xQueueCreate(8, sizeof(uint8_t));
	if (incoming_queue == nullptr || reply_queue == nullptr)
	{
		if (incoming_queue != nullptr)
		{
			vQueueDelete(incoming_queue);
			incoming_queue = nullptr;
		}
		if (reply_queue != nullptr)
		{
			vQueueDelete(reply_queue);
			reply_queue = nullptr;
		}
		diagnostics_log(diagnostic_error,
			"telegram",
			"Could not create Telegram event queues");
		return (false);
	}

	last_poll_at = millis();
	next_initial_poll_at = millis();
	next_reply_attempt_at = millis();
	created =
		xTaskCreate(telegram_worker, "telegram", 10'240, nullptr, 1, nullptr);
	if (created != pdPASS)
	{
		vQueueDelete(incoming_queue);
		incoming_queue = nullptr;
		vQueueDelete(reply_queue);
		reply_queue = nullptr;
		diagnostics_log(
			diagnostic_error, "telegram", "Could not start Telegram worker");
		return (false);
	}
	return (true);
}

void telegram_update(bool network_ready)
{
	if (network_ready && !previous_network_ready)
	{
		reset_pending_updates = true;
	}
	previous_network_ready = network_ready;
	wifi_ready = network_ready;
}

bool telegram_take_incoming_message(void)
{
	bool received_message;
	uint8_t event;

	received_message = false;
	event = 0;
	while (incoming_queue != nullptr &&
		xQueueReceive(incoming_queue, &event, 0) == pdTRUE)
	{
		received_message = true;
	}
	return (received_message);
}

bool telegram_send_affectionate_message(void)
{
	uint8_t request;

	request = 1;
	if (reply_queue == nullptr ||
		xQueueSend(reply_queue, &request, 0) != pdTRUE)
	{
		diagnostics_log(
			diagnostic_error, "telegram", "Could not queue affectionate reply");
		return (false);
	}
	return (true);
}
