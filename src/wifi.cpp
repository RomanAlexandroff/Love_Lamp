/**
 * @file
 * @brief Connects to Wi-Fi and runs the lamp's setup page.
 */
#include "firmware.h"

#include <DNSServer.h>
#include <WiFi.h>
#include <lwip/apps/sntp.h>
#include <lwip/tcpip.h>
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
bool light_sleep_network_deferred = false;
std::atomic<bool> portal_events_enabled(false);
std::atomic<bool> portal_client_connected(false);
std::atomic<bool> portal_client_disconnected(false);
uint32_t portal_started_at = 0;
uint32_t portal_exit_requested_at = 0;
bool portal_exit_requested = false;
bool portal_reconnect = false;
bool portal_reboot_requested = false;

void wifi_handle_event(arduino_event_id_t event, arduino_event_info_t info);
void wifi_start_association(void);
void wifi_handle_association_failure(void);
bool wifi_association_failure_was_reported(void);
bool wifi_defer_animation_network(void);
bool wifi_start_provisioning_portal(void);
void wifi_stop_provisioning_portal(void);
void wifi_handle_portal_root(void);
void wifi_handle_portal_manual(void);
void wifi_handle_portal_save(void);
void wifi_handle_portal_cancel(void);
void wifi_handle_portal_reboot(void);
void wifi_handle_touch_preview(void);
void wifi_handle_animation_preview(void);
void wifi_handle_animation_stop(void);
void wifi_handle_animation_apply(void);
bool wifi_portal_request_allowed(void);
bool wifi_parse_number(const String &value, uint32_t *number);
String wifi_provisioning_page(const String &status);
String wifi_manual_page(void);
String wifi_message_page(const char *message);

const char portal_style[] =
	"<style>"
	"*{box-sizing:border-box}"
	"body{margin:0;padding:16px;font-family:-apple-system,'Segoe UI',Roboto,"
	"Arial,sans-serif;background:#f4f6fb;color:#2b3040}"
	".card{max-width:480px;margin:0 auto;background:#fff;border-radius:16px;"
	"padding:24px;box-shadow:0 2px 12px rgba(30,40,80,.08)}"
	"h1{margin:0 0 4px;font-size:1.5rem;text-align:center}"
	".hint{margin:0 0 20px;text-align:center;color:#6b7285;font-size:.9rem}"
	".status{padding:10px 12px;margin-bottom:16px;border-radius:8px;"
	"background:#fdecec;color:#a02020;font-size:.9rem}"
	"label{display:block;margin:14px 0 6px;font-weight:600;font-size:.95rem}"
	"input[type=text],input[type=password],input[type=number],select{width:100%;"
	"padding:10px 12px;font-size:1rem;border:1px solid #d3d8e4;"
	"border-radius:8px;background:#fafbfd;color:inherit}"
	"input:focus{outline:2px solid #ff8fa8;border-color:#ff8fa8}"
	"input[type=range]{width:100%;accent-color:#e6456b}"
	"details{margin-top:20px;border:1px solid #e3e7f0;border-radius:10px;"
	"padding:0 14px 14px}"
	"summary{cursor:pointer;padding:14px 0 2px;font-weight:600;color:#4a5068}"
	"button{font:inherit;cursor:pointer;border-radius:8px;border:0;"
	"padding:11px 16px}"
	".primary{width:100%;margin-top:22px;background:#e6456b;color:#fff;"
	"font-weight:600}"
	".secondary{background:#eceff6;color:#2b3040}"
	".danger{margin-top:20px;background:#c62828;color:#fff}"
	".row{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}"
	".small{margin:8px 0 0;font-size:.85rem;color:#6b7285}"
	".cancel{width:100%;margin-top:10px;background:transparent;color:#6b7285}"
	".footer{margin:20px 0 0;text-align:center;font-size:.7rem;"
	"color:#b5bac6}"
	".manual{white-space:pre-line;line-height:1.55}"
	".manual h1{margin-bottom:0}"
	".manual-link{display:block;margin:20px 0;text-align:center;"
	"color:#a12750}"
	"</style>";

/** @brief Remember connection and setup-client events from Wi-Fi. */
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

/** @brief Start connecting to the saved Wi-Fi network. */
void wifi_start_association(void)
{
	String ssid;
	String password;

	if (!settings_has_wifi_credentials())
	{
		return;
	}
	if (!power_network_frequency())
	{
		next_association_attempt_at = millis() + 30'000;
		return;
	}
	light_sleep_network_deferred = false;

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

/** @brief Record a failed connection and plan the next try. */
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

/** @brief Say whether Wi-Fi reported a clear connection failure. */
bool wifi_association_failure_was_reported(void)
{
	return (association_failure_reason != 0);
}

/** @brief Decide whether an animation wake can leave Wi-Fi off for now. */
bool wifi_defer_animation_network(void)
{
	return (animation_dark_sleep_wakeup() && animation_is_active() &&
		!portal_active &&
		(!animation_is_illuminated() || !telegram_network_needed()));
}

/** @brief Start the setup network, DNS helper, and web page. */
bool wifi_start_provisioning_portal(void)
{
	if (portal_active)
		return (false);
	if (!power_network_frequency())
		return (false);
	light_sleep_network_deferred = false;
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
	portal_reboot_requested = false;
	diagnostics_log(diagnostic_info,
		"provisioning",
		"Open setup portal started. SSID: %s",
		lamp_config::provisioning_ap_name);
	return (true);
}

/** @brief Close setup and discard temporary previews and touch settings. */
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
	animation_preview_stop();
	touch_set_sensitivity(settings_touch_sensitivity());
	if (!WiFi.mode(WIFI_STA))
		diagnostics_log(diagnostic_error, "wifi", "Could not restore Wi-Fi");
	diagnostics_log(diagnostic_info, "provisioning", "Setup portal stopped");
}

/** @brief Show the setup page to a client on the setup network. */
void wifi_handle_portal_root(void)
{
	if (!wifi_portal_request_allowed())
		return;
	portal_server.send(
		200, "text/html; charset=utf-8", wifi_provisioning_page(""));
}

/** @brief Show the user manual to a client on the setup network. */
void wifi_handle_portal_manual(void)
{
	if (!wifi_portal_request_allowed())
		return;
	portal_server.send(
		200, "text/html; charset=utf-8", wifi_manual_page());
}

/** @brief Reject setup requests that did not arrive through the setup AP. */
bool wifi_portal_request_allowed(void)
{
	if (portal_server.client().localIP() == WiFi.softAPIP())
		return (true);
	portal_server.send(403,
		"text/plain; charset=utf-8",
		"Připojte se k nastavovací Wi-Fi síti.");
	return (false);
}

/** @brief Check and save the setup form, then ask the portal to close. */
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
	animation_preview_stop();
	if (!wifi_parse_number(portal_server.arg("brightness"), &brightness) ||
		brightness > 100 ||
		!wifi_parse_number(portal_server.arg("sensitivity"), &sensitivity) ||
		sensitivity < lamp_config::touch_sensitivity_min ||
		sensitivity > lamp_config::touch_sensitivity_max ||
		!wifi_parse_number(portal_server.arg("long_touch"), &duration) ||
		duration < lamp_config::long_touch_min_ms ||
		duration >= lamp_config::provisioning_touch_duration_ms)
	{
		portal_server.send(400,
			"text/html; charset=utf-8",
			wifi_provisioning_page("Neplatné nastavení."));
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
			"text/html; charset=utf-8",
			wifi_provisioning_page("Uložení se nezdařilo. Některá nastavení "
								   "mohla být uložena, zkuste to znovu."));
		return;
	}
	touch_set_sensitivity(sensitivity);
	touch_set_long_duration(duration);

	if (portal_reconnect)
		settings_set_wifi_association_failures(0);
	portal_server.send(
		200, "text/html; charset=utf-8", wifi_message_page("Uloženo."));
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
}

/** @brief Close setup without saving the form. */
void wifi_handle_portal_cancel(void)
{
	if (!wifi_portal_request_allowed())
		return;
	animation_preview_stop();
	portal_server.send(
		200, "text/html; charset=utf-8", wifi_message_page("Zrušeno."));
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
}

/** @brief Reply to the setup client, then request a restart. */
void wifi_handle_portal_reboot(void)
{
	if (!wifi_portal_request_allowed())
		return;
	portal_server.send(
		200, "text/html; charset=utf-8", wifi_message_page("Restartování."));
	portal_reboot_requested = true;
	portal_exit_requested = true;
	portal_exit_requested_at = millis();
}

/** @brief Try a touch sensitivity without saving it. */
void wifi_handle_touch_preview(void)
{
	uint32_t sensitivity;

	if (!wifi_portal_request_allowed())
		return;
	if (!wifi_parse_number(portal_server.arg("sensitivity"), &sensitivity) ||
		!touch_set_sensitivity(sensitivity))
	{
		portal_server.send(
			400, "text/plain; charset=utf-8", "Neplatná citlivost.");
		return;
	}
	portal_server.send(200,
		"text/plain; charset=utf-8",
		"Použito pro vyzkoušení; uložením ji zachováte.");
}

/** @brief Start the pattern preview requested from the setup page. */
void wifi_handle_animation_preview(void)
{
	uint32_t animation;

	if (!wifi_portal_request_allowed())
		return;
	if (!wifi_parse_number(portal_server.arg("animation"), &animation) ||
		animation >= animation_count() ||
		!animation_preview_start(static_cast<uint8_t>(animation)))
	{
		portal_server.send(400, "text/plain; charset=utf-8",
			"Neplatná animace.");
		return;
	}
	portal_server.send(200, "text/plain; charset=utf-8",
		"Ukázka se přehrává.");
}

/** @brief Stop the pattern preview requested from the setup page. */
void wifi_handle_animation_stop(void)
{
	if (!wifi_portal_request_allowed())
		return;
	animation_preview_stop();
	portal_server.send(200, "text/plain; charset=utf-8", "Ukázka zastavena.");
}

/** @brief Save the pattern selected on the setup page. */
void wifi_handle_animation_apply(void)
{
	uint32_t animation;

	if (!wifi_portal_request_allowed())
		return;
	animation_preview_stop();
	if (!wifi_parse_number(portal_server.arg("animation"), &animation) ||
		animation >= animation_count())
	{
		portal_server.send(400, "text/plain; charset=utf-8",
			"Neplatná animace.");
		return;
	}
	if (!animation_select(static_cast<uint8_t>(animation)))
	{
		portal_server.send(500, "text/plain; charset=utf-8",
			"Animaci se nepodařilo uložit.");
		return;
	}
	portal_server.send(200, "text/plain; charset=utf-8", "Animace uložena.");
}

/** @brief Read a short string of digits into number, if it is valid. */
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

/** @brief Build the setup page and show a status message if provided. */
String wifi_provisioning_page(const String &status)
{
	String page;
	uint8_t index;
	uint8_t selected;

	selected = settings_animation();
	page = "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
		   "<meta name='viewport' content='width=device-width,"
		   "initial-scale=1'><title>Nastavení lampy</title>";
	page += portal_style;
	page += "</head><body><div class='card'><h1>Nastavení lampy</h1>"
			"<p class='hint'>Prázdná pole ponechají uložené hodnoty.</p>"
			"<a class='manual-link' href='/manual'>Uživatelská příručka</a>";
	if (!status.isEmpty())
	{
		page += "<div class='status'>" + status + "</div>";
	}
	page += "<form method='post' action='/save'>"
			"<label for='ssid'>Název Wi-Fi sítě</label>"
			"<input id='ssid' name='ssid' type='text' "
			"autocapitalize='none' autocomplete='off'>"
			"<label for='wifi_password'>Heslo k Wi-Fi</label>"
			"<input id='wifi_password' name='wifi_password' type='password' "
			"autocomplete='off'>"
			"<label for='brightness'>Jas: "
			"<span id='brightness-value'>";
	page += String(lamp_get_brightness());
	page += "%</span></label>"
			"<input id='brightness' name='brightness' type='range' "
			"min='0' max='100' step='1' value='";
	page += String(lamp_get_brightness());
	page += "' oninput=\"document.getElementById('brightness-value')"
			".textContent=this.value+'%'\">"
			"<details><summary>Pokročilé nastavení</summary>"
			"<label for='animation'>Světelná animace</label>"
			"<select id='animation'>";
	for (index = 0; index < animation_count(); ++index)
	{
		page += "<option value='" + String(index) + "'";
		if (index == selected)
			page += " selected";
		page += ">";
		page += animation_name(index);
		page += "</option>";
	}
	page += "</select><div class='row'>"
			"<button type='button' class='secondary anim-button' "
			"onclick=\"anim('preview')\">Přehrát</button>"
			"<button type='button' class='secondary anim-button' "
			"onclick=\"anim('stop')\">Zastavit</button>"
			"<button type='button' class='secondary anim-button' "
			"onclick=\"anim('apply')\">Použít</button></div>"
			"<p class='small' id='anim-result' aria-live='polite'>"
			"Použít uloží zvolenou animaci. Ukázka používá nastavený jas.</p>"
			"<label for='sensitivity'>Citlivost dotyku: "
			"<span id='sensitivity-value'>";
	page += String(touch_get_sensitivity());
	page += "%</span></label>"
			"<input id='sensitivity' name='sensitivity' type='range' "
			"min='50' max='150' step='1' value='";
	page += String(touch_get_sensitivity());
	page += "' oninput=\"document.getElementById('sensitivity-value')"
			".textContent=this.value+'%'\">"
			"<div class='row'>"
			"<button type='button' class='secondary' "
			"onclick=\"let s=document.getElementById("
			"'sensitivity');s.value=100;s.oninput()\">Obnovit výchozí</button>"
			"<button type='button' class='secondary' "
			"onclick=\"fetch('/touch-preview',{"
			"method:'POST',headers:{'Content-Type':"
			"'application/x-www-form-urlencoded'},body:'sensitivity='+"
			"document.getElementById('sensitivity').value}).then(async r=>{"
			"let t=await r.text();document.getElementById('touch-result')"
			".textContent=t}).catch(()=>{document.getElementById("
			"'touch-result').textContent='Použití se nezdařilo.'})\">"
			"Použít</button></div>"
			"<p class='small' id='touch-result'>Použít slouží k vyzkoušení; "
			"uložením se citlivost zachová.</p>"
			"<label for='long_touch'>Délka dlouhého dotyku (ms)</label>"
			"<input id='long_touch' name='long_touch' "
			"type='number' min='100' max='4999' required value='";
	page += String(settings_long_touch_duration());
	page += "'>"
			"<label for='telegram_token'>Token Telegram bota</label>"
			"<input id='telegram_token' name='telegram_token' "
			"type='password' autocomplete='off'>"
			"<label for='telegram_chat'>ID chatu Telegramu</label>"
			"<input id='telegram_chat' name='telegram_chat' type='text' "
			"autocomplete='off'>"
			"<button type='submit' class='danger' form='reboot-form'>"
			"Reboot</button></details>"
			"<button type='submit' class='primary'>Uložit a ukončit</button>"
			"</form><form id='reboot-form' method='post' action='/reboot'>"
			"</form><form method='post' action='/cancel'>"
			"<button type='submit' class='cancel'>Zrušit</button></form>"
			"<p class='footer'>The Love Lamp. Developed by Roman Alexandrov"
			"</p></div><script>"
			"async function anim(action){"
			"let buttons=document.querySelectorAll('.anim-button');"
			"buttons.forEach(b=>b.disabled=true);"
			"try{let r=await fetch('/animation-'+action,{method:'POST',"
			"headers:{'Content-Type':'application/x-www-form-urlencoded'},"
			"body:'animation='+document.getElementById('animation').value});"
			"document.getElementById('anim-result').textContent=await r.text();"
			"}catch(e){document.getElementById('anim-result').textContent="
			"'Požadavek se nezdařil.'}"
			"finally{buttons.forEach(b=>b.disabled=false)}}"
			"</script></body></html>";
	return (page);
}

/** @brief Build the Czech user manual shown by the setup portal. */
String wifi_manual_page(void)
{
	String page;

	page = "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
		   "<meta name='viewport' content='width=device-width,"
		   "initial-scale=1'><title>Uživatelská příručka</title>";
	page += portal_style;
	page += "</head><body><div class='card'><main class='manual'>"
			"<h1>Uživatelská příručka</h1>\n\n"
			"<strong>Jak lampičku rozsvítím?</strong>\n"
			"Krátce se dotkni dotykového tlačítka. Každý další dotyk "
			"přepne světlo: teplé → studené → obě barvy → vypnuto - "
			"a takhle dokola.\n\n"
			"<strong>Jak Romanovi pošlu vzkaz, že na něj myslím?</strong>\n"
			"Podrž dotykové tlačítko asi jednu sekundu a pak ho pusť. "
			"Lampička dvakrát jemně zabliká teplým světlem, aby ti dala "
			"vědět, že dotyk rozpoznala a milý vzkaz už letí Romanovi. "
			"Takto můžeš poslat vzkaz, ať je lampička vypnutá, svítí, "
			"hraje světlem, nabíjí se nebo má otevřené nastavení.\n\n"
			"<strong>Co znamená, když lampička najednou sama začne hrát "
			"světlem?</strong>\n"
			"To znamená, že Roman na tebe myslí =) Tomu se říká "
			"<em>světelná animace</em> — je mnohem delší než krátká "
			"bliknutí, kterými lampička potvrzuje dotyk nebo otevření "
			"nastavení.\n"
			"Nejprve bude animace svítit tři minuty, pak lampička na dvě "
			"minuty zhasne. Potom bude střídat minutu animace a dvě minuty "
			"tmy, dokud ji nezastavíš, nejdéle však 12 hodin.\n\n"
			"<strong>Mohu světelnou animaci zastavit?</strong>\n"
			"Ovšem! Kdykoli se krátce dotkni dotykového tlačítka a animace "
			"se zastaví. Když místo krátkého dotyku podržíš tlačítko asi "
			"jednu sekundu, animace se zastaví a lampička zároveň pošle "
			"Romanovi vzkaz, že na něj myslíš =)\n"
			"Dotknout se tlačítka můžeš i během tmavé pauzy. Pokud lampička "
			"hned nezareaguje, zkus dotyk zopakovat. Po zastavení animace "
			"lampička se vždycky vrátí do původního stavu: pokud předtím "
			"svítila studeným světlem, bude zase svítit studeně; pokud "
			"byla vypnutá, zase se vypne.\n\n"
			"<strong>Co je ukázkový režim?</strong>\n"
			"Příkaz /demo v Telegramu spustí vybranou animaci bez "
			"plánovaných přestávek. Během ukázky je Wi-Fi vypnutá. "
			"Dotyk ukázku zastaví a obnoví předchozí stav lampičky. "
			"Po restartu se ukázka znovu nespustí.\n\n"
			"<strong>Jak otevřu Nastavení?</strong>\n"
			"Dotkni se dotykového tlačítka a podrž ho dokud lampička "
			"dvakrát rychle studeně neblikne. V telefonu se pak připoj "
			"k Wi-Fi <strong>White Love Lamp</strong>. Automatický se "
			"otevře stránka - občas to může nějakou dobu trvat. Pokud se "
			"stránka neotevře sama, napiš do prohlížeče "
			"<strong>192.168.4.1</strong>. Když se nikdo nepřipojí, "
			"Nastavení se po dvou minutách automaticky zavře.\n\n"
			"<strong>Jak změním jas nebo světelnou animaci?</strong>\n"
			"V Nastavení uprav jas a klepni na <strong>Uložit a ukončit"
			"</strong>. V <strong>Pokročilém nastavení</strong> si můžeš "
			"vybrat takovou světelnou animaci, kterou chceš aby ti "
			"ukazovala, že Roman na tebe myslí. Animaci můžeš nejdřív "
			"vyzkoušet tlačítkem <strong>Přehrát</strong>. Když se ti "
			"bude líbit, klepni na <strong>Použít</strong>.\n"
			"Při nulovém jasu neuvidíš světlo, animaci ani potvrzovací "
			"bliknutí.\n\n"
			"<strong>Jak poznám vybitou baterii?</strong>\n"
			"Světlo může slábnout a lampička nemusí reagovat na dotyk. "
			"Při velmi nízkém napětí se může také sama vypnout. Stačí ji "
			"připojit k nabíječce 5V, napříklád kterou nabijíš mobil.\n\n"
			"<strong>Co znamenají kontrolky nabíjení?</strong>\n"
			"Kontrolky nabíjení jsou vidět zespodu lampičky, nejlépe když "
			"je vypnutá.\n"
			"🔴 Červená: baterie se nabíjí.\n"
			"🟢 Zelená: baterie je plně nabitá a nabíjení skončilo.\n\n\n"
			"<em>S láskou, Roman</em> 💛"
			"</main><a class='manual-link' href='/'>Zpět na nastavení</a>"
			"</div></body></html>";
	return (page);
}

/** @brief Build a small page containing a setup result message. */
String wifi_message_page(const char *message)
{
	String page;

	page = "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
		   "<meta name='viewport' content='width=device-width,"
		   "initial-scale=1'><title>Nastavení lampy</title>";
	page += portal_style;
	page += "</head><body><div class='card'><h1>";
	page += message;
	page += "</h1></div></body></html>";
	return (page);
}
} // namespace

/** @brief Prepare Wi-Fi and the setup routes, then connect if needed. */
bool wifi_begin(void)
{
	if (!power_network_frequency())
		return (false);
	WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t info)
		{ wifi_handle_event(event, info); });
	WiFi.persistent(false);
	WiFi.setAutoReconnect(false);
	WiFi.mode(WIFI_STA);
	WiFi.setSleep(true);
	portal_server.on("/", HTTP_GET, []() { wifi_handle_portal_root(); });
	portal_server.on(
		"/manual", HTTP_GET, []() { wifi_handle_portal_manual(); });
	portal_server.on("/save", HTTP_POST, []() { wifi_handle_portal_save(); });
	portal_server.on(
		"/touch-preview", HTTP_POST, []() { wifi_handle_touch_preview(); });
	portal_server.on("/animation-preview", HTTP_POST,
		[]() { wifi_handle_animation_preview(); });
	portal_server.on("/animation-stop", HTTP_POST,
		[]() { wifi_handle_animation_stop(); });
	portal_server.on("/animation-apply", HTTP_POST,
		[]() { wifi_handle_animation_apply(); });
	portal_server.on(
		"/cancel", HTTP_POST, []() { wifi_handle_portal_cancel(); });
	portal_server.on(
		"/reboot", HTTP_POST, []() { wifi_handle_portal_reboot(); });
	portal_server.onNotFound([]() { wifi_handle_portal_root(); });
	// After a held-output wake, wait for network work before reconnecting.
	light_sleep_network_deferred = lamp_lit_deep_sleep_wakeup() &&
		!telegram_network_needed() && !ota_network_needed();
	if (wifi_defer_animation_network() || light_sleep_network_deferred)
	{
		if (!WiFi.mode(WIFI_OFF))
			diagnostics_log(
				diagnostic_error, "wifi", "Could not defer Wi-Fi");
		else
			power_idle_frequency();
	}
	else if (settings_has_wifi_credentials())
	{
		wifi_start_association();
	}
	else
	{
		diagnostics_log(diagnostic_warning, "wifi", "No saved Wi-Fi network");
		if (!WiFi.mode(WIFI_OFF))
			diagnostics_log(diagnostic_error, "wifi", "Could not stop Wi-Fi");
		else
			power_idle_frequency();
	}
	return (true);
}

/** @brief Handle setup requests, connection retries, and clock sync. */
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
			if (portal_reboot_requested)
			{
				// The setup page has had time to answer before restarting.
				diagnostics_log(
					diagnostic_info, "provisioning", "Rebooting");
				ESP.restart();
				return;
			}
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

	if (light_sleep_network_deferred &&
		(telegram_network_needed() || ota_network_needed()))
		light_sleep_network_deferred = false;
	if (!association_pending && settings_has_wifi_credentials() &&
		!portal_active && !wifi_defer_animation_network() &&
		!light_sleep_network_deferred &&
		static_cast<int32_t>(millis() - next_association_attempt_at) >= 0)
	{
		wifi_start_association();
	}
}

/** @brief Open the setup portal. */
bool wifi_start_provisioning(void)
{
	return (wifi_start_provisioning_portal());
}

/** @brief Say whether the lamp is connected to Wi-Fi. */
bool wifi_is_connected(void)
{
	return (WiFi.status() == WL_CONNECTED);
}

/** @brief Say whether the clock has a usable date for secure requests. */
bool wifi_time_is_synchronized(void)
{
	return (time(nullptr) >= 1'700'000'000);
}

/** @brief Say whether the setup portal is open. */
bool wifi_provisioning_is_active(void)
{
	return (portal_active);
}

/** @brief Turn Wi-Fi off before the lamp goes to sleep. */
bool wifi_stop_for_sleep(void)
{
	if (!WiFi.mode(WIFI_OFF))
	{
		diagnostics_log(diagnostic_error, "wifi", "Could not stop Wi-Fi");
		return (false);
	}
	association_pending = false;
	ap_association_established = false;
	time_sync_started = false;
	return (true);
}

bool wifi_stop_for_demo(void)
{
	wifi_stop_provisioning_portal();
#ifdef CONFIG_LWIP_TCPIP_CORE_LOCKING
	LOCK_TCPIP_CORE();
#endif
	if (sntp_enabled())
		sntp_stop();
#ifdef CONFIG_LWIP_TCPIP_CORE_LOCKING
	UNLOCK_TCPIP_CORE();
#endif
	return (wifi_stop_for_sleep());
}

/** @brief Keep Wi-Fi off after light sleep until network work is due. */
void wifi_defer_after_light_sleep(void)
{
	light_sleep_network_deferred = true;
}
