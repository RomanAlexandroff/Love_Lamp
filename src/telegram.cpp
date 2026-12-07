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
	"Myslím na tebe, lásko.",
	"Posílám ti pusu do Říma.",
	"Chybíš mi každý den.",
	"Objímám tě přes všechny kilometry.",
	"Miluji tě celým srdcem.",
	"Těším se, až tě zase uvidím.",
	"Jsi moje nejmilejší myšlenka.",
	"Posílám ti kousek svého srdce.",
	"S tebou je můj svět krásnější.",
	"Jsi moje radost, lásko.",
	"Dneska na tebe obzvlášť myslím.",
	"Přeji ti krásný den, miláčku.",
	"Posílám ti pohlazení na dálku.",
	"Už se nemůžu dočkat tvého objetí.",
	"Máš u mě schovanou velikou pusu.",
	"Jsem šťastná, že tě mám.",
	"Jsi moje bezpečné místo.",
	"I na dálku jsem s tebou.",
	"Moje srdce patří tobě.",
	"Posílám ti úsměv z Prahy.",
	"Každý den tě mám radši.",
	"Jsi můj nejoblíbenější člověk.",
	"Myslím na naše společné chvíle.",
	"Tvoje objetí mi moc chybí.",
	"Posílám ti tisíc malých pus.",
	"Jsem na tebe moc pyšná.",
	"Děkuji, že jsi v mém životě.",
	"Moc se těším na naši společnou budoucnost.",
	"Jsi moje sluníčko.",
	"Posílám ti hřejivé objetí.",
	"Ty a já, i když nás dělí dálka.",
	"Přeji ti klidný a krásný večer.",
	"Dobrou noc, moje lásko.",
	"Krásné ráno, miláčku.",
	"Držím tě za ruku alespoň v myšlenkách.",
	"Jsi to nejlepší, co mě potkalo.",
	"Tvůj úsměv mi rozjasní den.",
	"Posílám ti lásku z Prahy do Říma.",
	"Těším se na každý další den s tebou.",
	"Moje myšlenky dnes letí za tebou.",
	"Jsi moje nejkrásnější jistota.",
	"Ať víš, že tě moc miluji.",
	"Chybí mi tvůj hlas.",
	"Posílám ti něžnou pusu.",
	"S tebou je i obyčejný den krásný.",
	"Máš ve mně vždycky oporu.",
	"Miluji naše společné sny.",
	"Počítám dny do našeho setkání.",
	"Jsi můj domov, ať jsi kdekoli.",
	"Myslím na tebe před spaním.",
	"Posílám ti malé připomenutí, že tě miluji.",
	"Jsem ráda, že naše cesty vedou k sobě.",
	"Objala bych tě právě teď.",
	"Tvoje láska mě zahřívá i na dálku.",
	"Jsi moje nejoblíbenější část dne.",
	"Brzy budeme zase spolu, lásko.",
};

QueueHandle_t incoming_queue = nullptr;
QueueHandle_t reply_queue = nullptr;
QueueHandle_t ota_queue = nullptr;
volatile bool wifi_ready = false;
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

			if (!settings_telegram_updates_initialized())
			{
				if (static_cast<int32_t>(millis() - next_initial_poll_at) >= 0)
				{
					next_initial_poll_at = millis() + 30'000;
					if (telegram_poll_updates(true))
					{
						last_poll_at = millis();
					}
				}
			}
			else if (millis() - last_poll_at >=
				lamp_config::telegram_poll_interval_ms)
			{
				last_poll_at = millis();
				telegram_poll_updates(false);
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
	String text;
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
			text = message["text"] | "";
			if (text == "/ota")
			{
				incoming_message = 1;
				if (xQueueSend(ota_queue, &incoming_message, 0) != pdTRUE)
				{
					telegram_send_status("OTA request queue is full.");
					next_offset = update_id;
					break;
				}
				else
					telegram_send_status(
						"OTA check queued; it will start when the lamp is idle.");
				continue;
			}
			incoming_message = 1;
			if (xQueueSend(incoming_queue, &incoming_message, 0) != pdTRUE)
			{
				diagnostics_log(diagnostic_warning,
					"telegram",
					"Incoming-message queue is full");
				next_offset = update_id;
				break;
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
	JsonDocument document;
	DeserializationError error;
	String response_text;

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
	if (status == HTTP_CODE_OK)
	{
		response_text = http.getString();
		if (response != nullptr)
			*response = response_text;
	}
	http.end();
	if (status != HTTP_CODE_OK)
		return (false);
	error = deserializeJson(document, response_text);
	return (!error && document["ok"].as<bool>());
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
	ota_queue = xQueueCreate(8, sizeof(uint8_t));
	if (incoming_queue == nullptr || reply_queue == nullptr ||
		ota_queue == nullptr)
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
		if (ota_queue != nullptr)
		{
			vQueueDelete(ota_queue);
			ota_queue = nullptr;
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
		vQueueDelete(ota_queue);
		ota_queue = nullptr;
		diagnostics_log(
			diagnostic_error, "telegram", "Could not start Telegram worker");
		return (false);
	}
	return (true);
}

void telegram_update(bool network_ready)
{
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

bool telegram_take_ota_request(void)
{
	uint8_t request;
	bool received;

	received = false;
	while (ota_queue != nullptr &&
		xQueueReceive(ota_queue, &request, 0) == pdTRUE)
		received = true;
	return (received);
}

bool telegram_send_status(const char *text)
{
	String body;
	String response;

	body = "chat_id=" + telegram_encode_url(settings_telegram_chat_id()) +
		"&text=" + telegram_encode_url(text);
	if (!telegram_make_request("sendMessage", body, &response))
	{
		diagnostics_log(
			diagnostic_warning, "telegram", "Could not send status message");
		return (false);
	}
	return (true);
}
