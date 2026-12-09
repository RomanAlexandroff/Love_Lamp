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
bool wifi_portal_request_allowed(void);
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
	bool saved;

	if (!wifi_portal_request_allowed())
		return;
	ssid = portal_server.arg("ssid");
	password = portal_server.arg("wifi_password");
	token = portal_server.arg("telegram_token");
	chat_id = portal_server.arg("telegram_chat");
	saved = settings_save_network(
		ssid.c_str(), password.c_str(), token.c_str(), chat_id.c_str());
	if (!saved)
	{
		portal_server.send(400,
			"text/html",
			wifi_provisioning_page("Configuration was not saved."));
		return;
	}

	settings_set_wifi_association_failures(0);
	portal_server.send(200,
		"text/html",
		"<!doctype html><html><body>Saved. The lamp is "
		"reconnecting.</body></html>");
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
	portal_reconnect = true;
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
	page += "<form method='post' action='/save'>"
			"<label>Wi-Fi name <input name='ssid' required></label><br>"
			"<label>Wi-Fi password <input name='wifi_password' "
			"type='password'></label><br>"
			"<label>Telegram bot token <input name='telegram_token' "
			"type='password' required></label><br>"
			"<label>Telegram chat ID <input name='telegram_chat' "
			"required></label><br>"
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
