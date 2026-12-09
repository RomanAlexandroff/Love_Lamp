#include "firmware.h"

#include <DNSServer.h>
#include <WiFi.h>
#include <WebServer.h>
#include <atomic>
#include <time.h>

#include "config.h"

namespace
{
WebServer portal_server(80);
DNSServer dns_server;
uint32_t association_started_at = 0;
uint32_t next_association_attempt_at = 0;
volatile bool association_pending = false;
volatile bool ap_association_established = false;
volatile uint8_t association_failure_reason = 0;
bool portal_active = false;
bool time_sync_started = false;
std::atomic<bool> portal_events_enabled(false);
std::atomic<bool> portal_client_connected(false);
std::atomic<bool> portal_client_disconnected(false);
uint32_t portal_started_at = 0;
uint32_t portal_exit_requested_at = 0;
bool portal_exit_requested = false;
bool portal_reconnect = false;

void wifi_handle_event(arduino_event_id_t event, arduino_event_info_t info);
void wifi_start_association(void);
void wifi_handle_association_failure(void);
bool wifi_association_failure_was_reported(void);
bool wifi_start_provisioning_portal(void);
void wifi_stop_provisioning_portal(void);
void wifi_handle_portal_root(void);
void wifi_handle_portal_save(void);
void wifi_handle_portal_cancel(void);
void wifi_handle_touch_preview(void);
bool wifi_portal_request_allowed(void);
bool wifi_parse_number(const String &value, uint32_t *number);
String wifi_provisioning_page(const String &status);

void wifi_handle_event(arduino_event_id_t event, arduino_event_info_t info)
{
	uint8_t reason;

	if (portal_events_enabled.load())
	{
		if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED)
			portal_client_connected.store(true);
		else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED)
			portal_client_disconnected.store(true);
	}
	if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED)
	{
		ap_association_established = true;
		return;
	}
	if (event != ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
	{
		return;
	}

	reason = info.wifi_sta_disconnected.reason;
	if (association_pending &&
		(reason == WIFI_REASON_NO_AP_FOUND || reason == WIFI_REASON_AUTH_FAIL ||
			reason == WIFI_REASON_ASSOC_FAIL ||
			reason == WIFI_REASON_HANDSHAKE_TIMEOUT))
	{
		association_failure_reason = reason;
	}
	ap_association_established = false;
}

void wifi_start_association(void)
{
	String ssid;
	String password;

	if (!settings_has_wifi_credentials())
	{
		return;
	}

	if (portal_active)
	{
		WiFi.mode(WIFI_AP_STA);
	}
	else
	{
		WiFi.mode(WIFI_STA);
	}
	association_started_at = millis();
	association_failure_reason = 0;
	ap_association_established = false;
	association_pending = true;
	ssid = settings_wifi_ssid();
	password = settings_wifi_password();
	WiFi.begin(ssid.c_str(), password.c_str());
}

void wifi_handle_association_failure(void)
{
	uint8_t failures;

	association_pending = false;
	failures = min<uint8_t>(settings_wifi_association_failures() + 1, 255);
	settings_set_wifi_association_failures(failures);
	diagnostics_log(diagnostic_warning,
		"wifi",
		"Configured access-point association failed");
	next_association_attempt_at = millis() + 30'000;
}

bool wifi_association_failure_was_reported(void)
{
	return (association_failure_reason != 0);
}

bool wifi_start_provisioning_portal(void)
{
	if (portal_active)
		return (false);
	if (!WiFi.mode(WIFI_AP_STA))
	{
		diagnostics_log(diagnostic_error,
			"provisioning",
			"Could not enable setup access-point mode");
		return (false);
	}
	portal_client_connected.store(false);
	portal_client_disconnected.store(false);
	portal_events_enabled.store(true);
	if (!WiFi.softAP(lamp_config::provisioning_ap_name, nullptr, 1, 0, 1))
	{
		portal_events_enabled.store(false);
		diagnostics_log(diagnostic_error,
			"provisioning",
			"Could not start setup access point");
		if (!WiFi.mode(WIFI_STA))
			diagnostics_log(diagnostic_error, "wifi", "Could not restore Wi-Fi");
		return (false);
	}
	portal_active = true;
	if (!dns_server.start(53, "*", WiFi.softAPIP()))
	{
		diagnostics_log(diagnostic_error,
			"provisioning",
			"Could not start setup DNS server");
		wifi_stop_provisioning_portal();
		return (false);
	}
	portal_server.begin();
	portal_started_at = millis();
	portal_exit_requested = false;
	portal_reconnect = false;
	diagnostics_log(diagnostic_info,
		"provisioning",
		"Open setup portal started. SSID: %s",
		lamp_config::provisioning_ap_name);
	return (true);
}

void wifi_stop_provisioning_portal(void)
{
	if (!portal_active)
	{
		return;
	}
	portal_events_enabled.store(false);
	portal_server.stop();
	dns_server.stop();
	if (!WiFi.softAPdisconnect(true))
		diagnostics_log(
			diagnostic_error, "provisioning", "Could not stop setup AP");
	portal_active = false;
	touch_set_sensitivity(settings_touch_sensitivity());
	if (!WiFi.mode(WIFI_STA))
		diagnostics_log(diagnostic_error, "wifi", "Could not restore Wi-Fi");
	diagnostics_log(diagnostic_info, "provisioning", "Setup portal stopped");
}

void wifi_handle_portal_root(void)
{
	if (!wifi_portal_request_allowed())
		return;
	portal_server.send(200, "text/html", wifi_provisioning_page(""));
}

bool wifi_portal_request_allowed(void)
{
	if (portal_server.client().localIP() == WiFi.softAPIP())
		return (true);
	portal_server.send(403, "text/plain", "Connect to the setup Wi-Fi.");
	return (false);
}

void wifi_handle_portal_save(void)
{
	String ssid;
	String password;
	String token;
	String chat_id;
	uint32_t brightness;
	uint32_t sensitivity;
	uint32_t duration;

	if (!wifi_portal_request_allowed())
		return;
	if (!wifi_parse_number(portal_server.arg("brightness"), &brightness) ||
		brightness > 100 ||
		!wifi_parse_number(portal_server.arg("sensitivity"), &sensitivity) ||
		sensitivity < lamp_config::touch_sensitivity_min ||
		sensitivity > lamp_config::touch_sensitivity_max ||
		!wifi_parse_number(portal_server.arg("long_touch"), &duration) ||
		duration < lamp_config::long_touch_min_ms ||
		duration >= lamp_config::provisioning_touch_duration_ms)
	{
		portal_server.send(
			400, "text/html", wifi_provisioning_page("Invalid setting."));
		return;
	}
	ssid = portal_server.arg("ssid");
	password = portal_server.arg("wifi_password");
	token = portal_server.arg("telegram_token");
	chat_id = portal_server.arg("telegram_chat");
	if (!ssid.isEmpty() || !password.isEmpty())
		portal_reconnect = true;
	if (!settings_save_network(
			ssid.c_str(), password.c_str(), token.c_str(), chat_id.c_str()) ||
		(brightness != lamp_get_brightness() &&
			!lamp_set_brightness(static_cast<uint8_t>(brightness))) ||
		(sensitivity != settings_touch_sensitivity() &&
			!settings_set_touch_sensitivity(sensitivity)) ||
		(duration != settings_long_touch_duration() &&
			!settings_set_long_touch_duration(duration)))
	{
		portal_server.send(500,
			"text/html",
			wifi_provisioning_page(
				"Save failed. Some settings may have been saved; retry."));
		return;
	}
	touch_set_sensitivity(sensitivity);
	touch_set_long_duration(duration);

	if (portal_reconnect)
		settings_set_wifi_association_failures(0);
	portal_server.send(
		200, "text/html", "<!doctype html><html><body>Saved.</body></html>");
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
}

void wifi_handle_portal_cancel(void)
{
	if (!wifi_portal_request_allowed())
		return;
	portal_server.send(
		200, "text/html", "<!doctype html><html><body>Cancelled.</body></html>");
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
}

void wifi_handle_touch_preview(void)
{
	uint32_t sensitivity;

	if (!wifi_portal_request_allowed())
		return;
	if (!wifi_parse_number(portal_server.arg("sensitivity"), &sensitivity) ||
		!touch_set_sensitivity(sensitivity))
	{
		portal_server.send(400, "text/plain", "Invalid sensitivity.");
		return;
	}
	portal_server.send(200, "text/plain", "Applied for testing; save to keep.");
}

bool wifi_parse_number(const String &value, uint32_t *number)
{
	uint32_t parsed;
	size_t i;

	parsed = 0;
	if (value.isEmpty() || value.length() > 4)
		return (false);
	for (i = 0; i < value.length(); ++i)
	{
		if (value[i] < '0' || value[i] > '9')
			return (false);
		parsed = parsed * 10 + value[i] - '0';
	}
	*number = parsed;
	return (true);
}

String wifi_provisioning_page(const String &status)
{
	String page;

	page = "<!doctype html><html><meta name='viewport' "
		   "content='width=device-width'>"
		   "<title>Affection Lamp setup</title><h1>Affection Lamp setup</h1>";
	if (!status.isEmpty())
	{
		page += "<p>" + status + "</p>";
	}
	page += "<p>Leave credential fields blank to keep their saved values.</p>"
			"<form method='post' action='/save'>"
			"<label for='brightness'>Brightness: "
			"<span id='brightness-value'>";
	page += String(lamp_get_brightness());
	page += "%</span></label><br>"
			"<input id='brightness' name='brightness' type='range' "
			"min='0' max='100' step='1' value='";
	page += String(lamp_get_brightness());
	page += "' oninput=\"document.getElementById('brightness-value')"
			".textContent=this.value+'%'\"><br>"
			"<label for='sensitivity'>Touch sensitivity: "
			"<span id='sensitivity-value'>";
	page += String(touch_get_sensitivity());
	page += "%</span></label><br>"
			"<input id='sensitivity' name='sensitivity' type='range' "
			"min='50' max='150' step='1' value='";
	page += String(touch_get_sensitivity());
	page += "' oninput=\"document.getElementById('sensitivity-value')"
			".textContent=this.value+'%'\"><br>"
			"<button type='button' onclick=\"let s=document.getElementById("
			"'sensitivity');s.value=100;s.oninput()\">Restore default</button>"
			"<button type='button' onclick=\"fetch('/touch-preview',{"
			"method:'POST',headers:{'Content-Type':"
			"'application/x-www-form-urlencoded'},body:'sensitivity='+"
			"document.getElementById('sensitivity').value}).then(async r=>{"
			"let t=await r.text();document.getElementById('touch-result')"
			".textContent=t}).catch(()=>{document.getElementById("
			"'touch-result').textContent='Apply failed.'})\">Apply</button>"
			"<p id='touch-result'>Apply tests temporarily; Save keeps it.</p>"
			"<label>Long touch duration (ms) <input name='long_touch' "
			"type='number' min='100' max='4999' required value='";
	page += String(settings_long_touch_duration());
	page += "'></label><br>"
			"<label>Wi-Fi name <input name='ssid'></label><br>"
			"<label>Wi-Fi password <input name='wifi_password' "
			"type='password'></label><br>"
			"<label>Telegram bot token <input name='telegram_token' "
			"type='password'></label><br>"
			"<label>Telegram chat ID <input name='telegram_chat'></label><br>"
			"<button type='submit'>Save and exit</button></form>"
			"<form method='post' action='/cancel'>"
			"<button type='submit'>Cancel</button></form></html>";
	return (page);
}
} // namespace

bool wifi_begin(void)
{
	WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t info)
		{ wifi_handle_event(event, info); });
	WiFi.persistent(false);
	WiFi.setAutoReconnect(false);
	WiFi.mode(WIFI_STA);
	WiFi.setSleep(true);
	portal_server.on("/", HTTP_GET, []() { wifi_handle_portal_root(); });
	portal_server.on("/save", HTTP_POST, []() { wifi_handle_portal_save(); });
	portal_server.on(
		"/touch-preview", HTTP_POST, []() { wifi_handle_touch_preview(); });
	portal_server.on(
		"/cancel", HTTP_POST, []() { wifi_handle_portal_cancel(); });
	portal_server.onNotFound([]() { wifi_handle_portal_root(); });
	if (settings_has_wifi_credentials())
	{
		wifi_start_association();
	}
	else
	{
		diagnostics_log(diagnostic_warning, "wifi", "No saved Wi-Fi network");
	}
	return (true);
}

void wifi_update(void)
{
	if (portal_active)
	{
		if ((portal_exit_requested &&
				millis() - portal_exit_requested_at >= 250) ||
			(!portal_exit_requested &&
				(portal_client_disconnected.load() ||
					(!portal_client_connected.load() &&
						millis() - portal_started_at >=
							lamp_config::provisioning_timeout_ms))))
		{
			wifi_stop_provisioning_portal();
			if (portal_reconnect)
			{
				next_association_attempt_at = millis();
				wifi_start_association();
			}
		}
		else if (!portal_exit_requested)
		{
			dns_server.processNextRequest();
			portal_server.handleClient();
		}
	}

	if (WiFi.status() == WL_CONNECTED)
	{
		if (association_pending)
		{
			association_pending = false;
			settings_set_wifi_association_failures(0);
			time_sync_started = false;
			diagnostics_log(diagnostic_info,
				"wifi",
				"Associated with configured access point");
		}
		if (!time_sync_started)
		{
			configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
			time_sync_started = true;
			diagnostics_log(diagnostic_info,
				"time",
				"Started system clock synchronization");
		}
		return;
	}

	time_sync_started = false;
	if (association_pending &&
		millis() - association_started_at >=
			lamp_config::wifi_association_timeout_ms)
	{
		if (wifi_association_failure_was_reported())
		{
			wifi_handle_association_failure();
		}
		else
		{
			association_pending = false;
			next_association_attempt_at = millis() + 30'000;
			if (ap_association_established)
			{
				diagnostics_log(diagnostic_warning,
					"wifi",
					"AP association succeeded but IP setup did not complete; "
					"not counting a failure");
			}
			else
			{
				diagnostics_log(diagnostic_warning,
					"wifi",
					"Association timed out without a confirmed "
					"AP-association failure");
			}
		}
	}

	if (!association_pending && settings_has_wifi_credentials() &&
		!portal_active &&
		static_cast<int32_t>(millis() - next_association_attempt_at) >= 0)
	{
		wifi_start_association();
	}
}

bool wifi_start_provisioning(void)
{
	return (wifi_start_provisioning_portal());
}

bool wifi_is_connected(void)
{
	return (WiFi.status() == WL_CONNECTED);
}

bool wifi_time_is_synchronized(void)
{
	return (time(nullptr) >= 1'700'000'000);
}

bool wifi_provisioning_is_active(void)
{
	return (portal_active);
}

bool wifi_stop_for_sleep(void)
{
	if (!WiFi.mode(WIFI_OFF))
	{
		diagnostics_log(diagnostic_error, "wifi", "Could not stop Wi-Fi");
		return (false);
	}
	return (true);
}
