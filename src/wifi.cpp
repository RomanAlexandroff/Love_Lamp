#include "firmware.h"

#include <DNSServer.h>
#include <WiFi.h>
#include <WebServer.h>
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

void wifi_handle_event(arduino_event_id_t event, arduino_event_info_t info);
void wifi_start_association(void);
void wifi_handle_association_failure(void);
bool wifi_association_failure_was_reported(void);
void wifi_update_provisioning_eligibility(void);
void wifi_start_provisioning_portal(void);
void wifi_stop_provisioning_portal(void);
void wifi_handle_portal_root(void);
void wifi_handle_portal_save(void);
String wifi_provisioning_page(const String &status);

void wifi_handle_event(arduino_event_id_t event, arduino_event_info_t info)
{
	uint8_t reason;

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
	if (failures >= 3)
	{
		settings_set_provisioning_eligible(true);
	}

	diagnostics_log(diagnostic_warning,
		"wifi",
		"Configured access-point association failed");
	next_association_attempt_at = millis() + 30'000;
}

bool wifi_association_failure_was_reported(void)
{
	return (association_failure_reason != 0);
}

void wifi_update_provisioning_eligibility(void)
{
	if (!settings_has_wifi_credentials() ||
		settings_wifi_association_failures() >= 3)
	{
		settings_set_provisioning_eligible(true);
	}
}

void wifi_start_provisioning_portal(void)
{
	String ap_name;
	String ap_password;

	if (portal_active || !battery_provisioning_power_available())
	{
		return;
	}

	ap_name = lamp_config::provisioning_ap_prefix;
	ap_name += String(static_cast<uint32_t>(ESP.getEfuseMac()), HEX);
	ap_password = settings_provisioning_password();
	if (ap_password.length() < 8)
	{
		diagnostics_log(diagnostic_error,
			"provisioning",
			"Could not load a setup access-point password");
		return;
	}
	WiFi.mode(WIFI_AP_STA);
	if (!WiFi.softAP(ap_name.c_str(), ap_password.c_str()))
	{
		diagnostics_log(diagnostic_error,
			"provisioning",
			"Could not start setup access point");
		return;
	}

	dns_server.start(53, "*", WiFi.softAPIP());
	portal_server.on("/", HTTP_GET, []() { wifi_handle_portal_root(); });
	portal_server.on("/save", HTTP_POST, []() { wifi_handle_portal_save(); });
	portal_server.onNotFound([]() { wifi_handle_portal_root(); });
	portal_server.begin();
	portal_active = true;
	diagnostics_log(diagnostic_info,
		"provisioning",
		"Setup portal started. SSID: %s, password: %s",
		ap_name.c_str(),
		ap_password.c_str());
}

void wifi_stop_provisioning_portal(void)
{
	if (!portal_active)
	{
		return;
	}
	portal_server.stop();
	dns_server.stop();
	WiFi.softAPdisconnect(true);
	portal_active = false;
	WiFi.mode(WIFI_STA);
}

void wifi_handle_portal_root(void)
{
	portal_server.send(200, "text/html", wifi_provisioning_page(""));
}

void wifi_handle_portal_save(void)
{
	String ssid;
	String password;
	String token;
	String chat_id;
	bool saved;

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
	settings_set_provisioning_eligible(false);
	portal_server.send(200,
		"text/html",
		"<!doctype html><html><body>Saved. The lamp is "
		"reconnecting.</body></html>");
	wifi_stop_provisioning_portal();
	next_association_attempt_at = millis();
	wifi_start_association();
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
			"<button type='submit'>Save</button></form></html>";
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
	wifi_update_provisioning_eligibility();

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
		dns_server.processNextRequest();
		portal_server.handleClient();
	}

	if (WiFi.status() == WL_CONNECTED)
	{
		if (association_pending)
		{
			association_pending = false;
			settings_set_wifi_association_failures(0);
			settings_set_provisioning_eligible(false);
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

	wifi_update_provisioning_eligibility();
	if (settings_provisioning_eligible() &&
		battery_provisioning_power_available())
	{
		wifi_start_provisioning_portal();
	}

	if (!association_pending && settings_has_wifi_credentials() &&
		!portal_active &&
		static_cast<int32_t>(millis() - next_association_attempt_at) >= 0)
	{
		wifi_start_association();
	}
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
