/**
 * @file
 * @brief Exchanges messages and commands with the allowed Telegram chat.
 */
#include "firmware.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <esp_rtc_time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <time.h>

#include "config.h"

namespace
{
enum e_reply_request
{
	reply_request_affectionate = 1,
	reply_request_acknowledgement
};

typedef struct s_telegram_device_state
{
	t_lamp_mode lamp_mode;
	uint8_t brightness;
	bool animation_active;
	bool feedback_active;
} t_telegram_device_state;

constexpr char animation_acknowledgement[] =
	"Ivanka si všimla tvého projevu";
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
QueueHandle_t device_state_queue = nullptr;
SemaphoreHandle_t worker_mutex = nullptr;
SemaphoreHandle_t demo_resume = nullptr;
RTC_DATA_ATTR uint64_t next_poll_us = 0;
volatile bool wifi_ready = false;
std::atomic<bool> poll_allowed(false);
std::atomic<bool> demo_requested(false);
bool poll_attempted = false;
bool telegram_initialized = false;
uint32_t last_poll_at = 0;
uint32_t next_initial_poll_at = 0;
uint32_t next_reply_attempt_at = 0;
uint32_t next_acknowledgement_attempt_at = 0;

bool telegram_poll_updates(bool discard_pending);
bool telegram_enqueue_affectionate_reply(void);
bool telegram_send_pending_reply(void);
void telegram_handle_reply_request(uint8_t request);
bool telegram_send_pending_acknowledgement(void);
bool telegram_make_request(
	const String &method, const String &body, String *response);
String telegram_encode_url(const String &value);
bool telegram_send_device_status(void);

/** @brief Send queued messages and check for updates off the main loop. */
void telegram_worker(void *context)
{
	uint8_t request;

	(void)context;
	request = 0;
	while (true)
	{
		xSemaphoreTake(worker_mutex, portMAX_DELAY);
		if (demo_requested.load())
		{
			xSemaphoreGive(worker_mutex);
			xSemaphoreTake(demo_resume, portMAX_DELAY);
			continue;
		}
		if (!telegram_initialized && settings_has_telegram_credentials())
			telegram_initialized = true;
		while (xQueueReceive(reply_queue, &request, 0) == pdTRUE)
			telegram_handle_reply_request(request);
		if (wifi_ready && telegram_initialized)
		{
			// Failed sends wait 30 seconds; successful sends can continue.
			if (settings_pending_acknowledgements() > 0 &&
				static_cast<int32_t>(
					millis() - next_acknowledgement_attempt_at) >= 0)
			{
				next_acknowledgement_attempt_at = millis() + 30'000;
				if (telegram_send_pending_acknowledgement())
					next_acknowledgement_attempt_at = millis();
			}
			if (!settings_pending_reply().isEmpty() &&
				static_cast<int32_t>(millis() - next_reply_attempt_at) >= 0)
			{
				next_reply_attempt_at = millis() + 30'000;
				if (telegram_send_pending_reply())
					next_reply_attempt_at = millis();
			}

			if (poll_allowed.load() &&
				!settings_telegram_updates_initialized())
			{
				if (static_cast<int32_t>(millis() - next_initial_poll_at) >= 0)
				{
					next_initial_poll_at = millis() + 30'000;
					poll_attempted = true;
					if (telegram_poll_updates(true))
					{
						last_poll_at = millis();
					}
					next_poll_us = esp_rtc_get_time_us() +
						static_cast<uint64_t>(
							lamp_config::telegram_poll_interval_ms) * 1000;
				}
			}
			else if (poll_allowed.load() &&
				settings_telegram_updates_initialized() &&
				millis() - last_poll_at >=
				lamp_config::telegram_poll_interval_ms)
			{
				last_poll_at = millis();
				poll_attempted = true;
				telegram_poll_updates(false);
				next_poll_us = esp_rtc_get_time_us() +
					static_cast<uint64_t>(
						lamp_config::telegram_poll_interval_ms) * 1000;
			}
		}
		xSemaphoreGive(worker_mutex);
		vTaskDelay(pdMS_TO_TICKS(100));
	}
}

/** @brief Save a requested reply so it can be sent now or later. */
void telegram_handle_reply_request(uint8_t request)
{
	if (request == reply_request_acknowledgement)
	{
		if (!settings_add_acknowledgement())
			diagnostics_log(diagnostic_error,
				"telegram",
				"Could not persist animation acknowledgement");
		else
			next_acknowledgement_attempt_at = millis();
		return;
	}
	if (request != reply_request_affectionate)
	{
		diagnostics_log(diagnostic_error, "telegram", "Unknown reply request");
		return;
	}
	if (telegram_enqueue_affectionate_reply() && wifi_ready &&
		telegram_initialized)
		next_reply_attempt_at = millis();
}

/** @brief Send one saved acknowledgement and remove it after success. */
bool telegram_send_pending_acknowledgement(void)
{
	if (!telegram_send_status(animation_acknowledgement))
		return (false);
	if (!settings_remove_acknowledgement())
	{
		diagnostics_log(diagnostic_error,
			"telegram",
			"Could not clear animation acknowledgement");
		return (false);
	}
	diagnostics_log(
		diagnostic_info, "telegram", "Animation acknowledgement sent");
	return (true);
}

/** @brief Pick a friendly message and save it for sending. */
bool telegram_enqueue_affectionate_reply(void)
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
		return (false);
	}
	diagnostics_log(diagnostic_info, "telegram", "Affectionate reply queued");
	return (true);
}

/** @brief Send saved friendly messages and clear them after success. */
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

/**
 * @brief Fetch Telegram updates and handle messages from the allowed chat.
 *
 * The first check can discard old updates so they do not surprise the user.
 */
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
			if (text == "/status")
			{
				if (!telegram_send_device_status())
				{
					next_offset = update_id;
					break;
				}
				continue;
			}
			if (text == "/reboot")
			{
				// Remember this command first so reboot does not repeat it.
				settings_set_last_telegram_update_id(next_offset);
				telegram_send_status("Rebooting.");
				delay(250);
				ESP.restart();
				return (true);
			}
			if (text == "/demo")
			{
				if (!ota_request_demo())
				{
					diagnostics_log(diagnostic_error, "telegram",
						"Could not prepare demo mode");
					next_offset = update_id;
					break;
				}
				settings_set_last_telegram_update_id(next_offset);
				if (settings_last_telegram_update_id() != next_offset)
				{
					ota_demo_finished();
					diagnostics_log(diagnostic_error, "telegram",
						"Could not save demo command offset");
					return (false);
				}
				telegram_send_status(
					"Demo command received. Starting demo mode.");
				demo_requested.store(true);
				break;
			}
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
			if (text.length() > 0 && text[0] == '/')
			{
				diagnostics_log(
					diagnostic_info, "telegram", "Unknown command ignored");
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

/** @brief Send the latest lamp, time, and Wi-Fi status to the chat. */
bool telegram_send_device_status(void)
{
	t_telegram_device_state state;
	time_t now;
	struct tm utc;
	char time_text[32];
	char number[32];
	String text;
	const char *light;

	if (device_state_queue == nullptr ||
		xQueuePeek(device_state_queue, &state, 0) != pdTRUE)
	{
		diagnostics_log(
			diagnostic_warning, "telegram", "Device status is not ready");
		return (false);
	}
	text = "Firmware: ";
	text += lamp_config::firmware_version;
	text += "\nSystem time: ";
	now = time(nullptr);
	if (now < 1'700'000'000 || gmtime_r(&now, &utc) == nullptr ||
		strftime(time_text, sizeof(time_text), "%Y-%m-%d %H:%M:%S UTC", &utc) ==
			0)
		text += "unavailable";
	else
		text += time_text;
	text += "\nWi-Fi SSID: ";
	if (WiFi.status() == WL_CONNECTED)
	{
		text += WiFi.SSID();
		snprintf(number, sizeof(number), "%ld dBm",
			static_cast<long>(WiFi.RSSI()));
		text += "\nWi-Fi signal: ";
		text += number;
	}
	else
		text += "disconnected\nWi-Fi signal: unavailable";
	light = "off";
	if (state.animation_active)
		light = "running the animation";
	else if (state.lamp_mode == lamp_mode_warm)
		light = "warm";
	else if (state.lamp_mode == lamp_mode_cold)
		light = "cold";
	else if (state.lamp_mode == lamp_mode_mixed)
		light = "mix";
	text += "\nLights: ";
	text += light;
	if (state.feedback_active)
		text += " (temporary feedback active)";
	snprintf(number, sizeof(number), "%u%%",
		static_cast<unsigned int>(state.brightness));
	text += "\nBrightness: ";
	text += number;
	return (telegram_send_status(text.c_str()));
}

/** @brief Make a secure Telegram request and check its reply for success. */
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

/** @brief Escape text so it can safely travel in a web request. */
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

/** @brief Make the message queues and start the Telegram worker. */
bool telegram_begin(void)
{
	BaseType_t created;
	uint64_t now;
	uint64_t remaining_ms;

	telegram_initialized = settings_has_telegram_credentials();
	incoming_queue = xQueueCreate(8, sizeof(uint8_t));
	reply_queue = xQueueCreate(8, sizeof(uint8_t));
	ota_queue = xQueueCreate(8, sizeof(uint8_t));
	device_state_queue = xQueueCreate(1, sizeof(t_telegram_device_state));
	worker_mutex = xSemaphoreCreateMutex();
	demo_resume = xSemaphoreCreateBinary();
	if (incoming_queue == nullptr || reply_queue == nullptr ||
		ota_queue == nullptr || device_state_queue == nullptr ||
		worker_mutex == nullptr || demo_resume == nullptr)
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
		if (device_state_queue != nullptr)
		{
			vQueueDelete(device_state_queue);
			device_state_queue = nullptr;
		}
		if (worker_mutex != nullptr)
		{
			vSemaphoreDelete(worker_mutex);
			worker_mutex = nullptr;
		}
		if (demo_resume != nullptr)
		{
			vSemaphoreDelete(demo_resume);
			demo_resume = nullptr;
		}
		diagnostics_log(diagnostic_error,
			"telegram",
			"Could not create Telegram event queues");
		return (false);
	}

	last_poll_at = millis() - lamp_config::telegram_poll_interval_ms;
	poll_attempted = false;
	now = esp_rtc_get_time_us();
	// Keep the next poll time across deep sleep instead of polling on wake.
	if (power_deep_sleep_wakeup() && next_poll_us != 0)
	{
		remaining_ms = 0;
		if (next_poll_us > now)
			remaining_ms = (next_poll_us - now + 999) / 1000;
		if (remaining_ms > lamp_config::telegram_poll_interval_ms)
			remaining_ms = lamp_config::telegram_poll_interval_ms;
		last_poll_at = millis() -
			(lamp_config::telegram_poll_interval_ms - remaining_ms);
		poll_attempted = true;
	}
	next_initial_poll_at = millis();
	next_reply_attempt_at = millis();
	next_acknowledgement_attempt_at = millis();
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
		vQueueDelete(device_state_queue);
		device_state_queue = nullptr;
		vSemaphoreDelete(worker_mutex);
		worker_mutex = nullptr;
		vSemaphoreDelete(demo_resume);
		demo_resume = nullptr;
		diagnostics_log(
			diagnostic_error, "telegram", "Could not start Telegram worker");
		return (false);
	}
	return (true);
}

/** @brief Share the lamp and network state with the Telegram worker. */
void telegram_update(bool network_ready)
{
	t_telegram_device_state state;

	state.lamp_mode = lamp_get_mode();
	state.brightness = lamp_get_brightness();
	state.animation_active = animation_is_active();
	state.feedback_active = animation_feedback_is_active();
	poll_allowed.store(!state.animation_active || animation_is_illuminated());
	if (device_state_queue != nullptr &&
		xQueueOverwrite(device_state_queue, &state) != pdTRUE)
		diagnostics_log(
			diagnostic_error, "telegram", "Could not update device status");
	wifi_ready = network_ready;
}

bool telegram_demo_requested(void)
{
	return (demo_requested.load());
}

bool telegram_demo_worker_idle(void)
{
	if (worker_mutex == nullptr || xSemaphoreTake(worker_mutex, 0) != pdTRUE)
		return (false);
	xSemaphoreGive(worker_mutex);
	return (true);
}

void telegram_demo_finished(void)
{
	demo_requested.store(false);
	if (demo_resume != nullptr)
		xSemaphoreGive(demo_resume);
}

/** @brief Clear incoming message events and say whether any were waiting. */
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

/** @brief Queue a request to send a friendly message. */
bool telegram_send_affectionate_message(void)
{
	uint8_t request;

	request = reply_request_affectionate;
	if (reply_queue == nullptr ||
		xQueueSend(reply_queue, &request, 0) != pdTRUE)
	{
		diagnostics_log(
			diagnostic_error, "telegram", "Could not queue affectionate reply");
		return (false);
	}
	return (true);
}

/** @brief Queue a reply saying that the message animation was noticed. */
bool telegram_send_animation_acknowledgement(void)
{
	uint8_t request;

	request = reply_request_acknowledgement;
	if (reply_queue == nullptr ||
		xQueueSend(reply_queue, &request, 0) != pdTRUE)
	{
		diagnostics_log(diagnostic_error,
			"telegram",
			"Could not queue animation acknowledgement");
		return (false);
	}
	return (true);
}

/** @brief Clear update requests and say whether any were waiting. */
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

/** @brief Send text to the configured Telegram chat. */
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

/**
 * @brief Check for pending work and lock the worker before sleep.
 * @return True with the worker locked; call telegram_cancel_sleep on return.
 */
bool telegram_prepare_sleep(bool require_poll)
{
	if (worker_mutex == nullptr ||
		xSemaphoreTake(worker_mutex, 0) != pdTRUE)
		return (false);
	if ((require_poll && settings_has_telegram_credentials() &&
			(!poll_attempted || esp_rtc_get_time_us() >= next_poll_us)) ||
		(wifi_ready && telegram_initialized &&
			settings_pending_acknowledgements() > 0 &&
			static_cast<int32_t>(
				millis() - next_acknowledgement_attempt_at) >= 0) ||
		(wifi_ready && telegram_initialized &&
			!settings_pending_reply().isEmpty() &&
			static_cast<int32_t>(millis() - next_reply_attempt_at) >= 0) ||
		uxQueueMessagesWaiting(incoming_queue) != 0 ||
		uxQueueMessagesWaiting(reply_queue) != 0 ||
		uxQueueMessagesWaiting(ota_queue) != 0)
	{
		xSemaphoreGive(worker_mutex);
		return (false);
	}
	return (true);
}

/** @brief Unlock the Telegram worker after sleep is cancelled or ends. */
void telegram_cancel_sleep(void)
{
	if (worker_mutex != nullptr)
		xSemaphoreGive(worker_mutex);
}

/** @brief Return how long to sleep before the next Telegram check. */
uint64_t telegram_sleep_interval_us(void)
{
	uint64_t now;

	if (!poll_attempted)
		return (static_cast<uint64_t>(
			lamp_config::telegram_poll_interval_ms) * 1000);
	now = esp_rtc_get_time_us();
	// If a check is overdue, sleep for a full interval instead of retrying fast.
	if (now >= next_poll_us)
		return (static_cast<uint64_t>(
			lamp_config::telegram_poll_interval_ms) * 1000);
	return (next_poll_us - now);
}

/** @brief Say whether a message or due check needs the network. */
bool telegram_network_needed(void)
{
	if (!settings_pending_reply().isEmpty() ||
		settings_pending_acknowledgements() > 0)
		return (true);
	if (!settings_has_telegram_credentials())
		return (false);
	return (next_poll_us == 0 || esp_rtc_get_time_us() >= next_poll_us);
}
