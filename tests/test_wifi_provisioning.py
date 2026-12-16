import pathlib
import subprocess
import tempfile
import unittest
from html.parser import HTMLParser


ROOT = pathlib.Path(__file__).resolve().parent.parent


class ManualTextParser(HTMLParser):
    def __init__(self):
        super().__init__()
        self.in_manual = False
        self.text = ""

    def handle_starttag(self, tag, attrs):
        if tag == "main":
            self.in_manual = True

    def handle_endtag(self, tag):
        if tag == "main":
            self.in_manual = False

    def handle_data(self, data):
        if self.in_manual:
            self.text += data


class WifiProvisioningTests(unittest.TestCase):
    def test_manual_portal_lifecycle(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "lwip" / "apps").mkdir(parents=True)
            (path / "lwip" / "apps" / "sntp.h").write_text(
                "#pragma once\nbool sntp_enabled();\nvoid sntp_stop();\n"
            )
            (path / "lwip" / "tcpip.h").write_text("#pragma once\n")
            for name in ("wifi.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
using std::min;
class String : public std::string {
public:
    using std::string::string;
    String(const std::string &value) : std::string(value) {}
    String(unsigned char value) : std::string(std::to_string(value)) {}
    String(uint32_t value) : std::string(std::to_string(value)) {}
    bool isEmpty() const { return empty(); }
};
uint32_t millis();
void configTime(int, int, const char *, const char *);
struct FakeEsp { void restart(); };
extern FakeEsp ESP;
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
""")
            (path / "WiFi.h").write_text("""
#pragma once
#include "Arduino.h"
enum arduino_event_id_t {
    ARDUINO_EVENT_WIFI_STA_CONNECTED, ARDUINO_EVENT_WIFI_STA_DISCONNECTED,
    ARDUINO_EVENT_WIFI_AP_STACONNECTED, ARDUINO_EVENT_WIFI_AP_STADISCONNECTED
};
struct arduino_event_info_t { struct { uint8_t reason; } wifi_sta_disconnected; };
enum {
    WIFI_REASON_NO_AP_FOUND = 1, WIFI_REASON_AUTH_FAIL, WIFI_REASON_ASSOC_FAIL,
    WIFI_REASON_HANDSHAKE_TIMEOUT, WIFI_AP_STA, WIFI_STA, WIFI_OFF, WL_CONNECTED
};
class FakeWiFi {
public:
    bool ap_ok = true;
    int status_value = 0;
    int starts = 0;
    int stops = 0;
    int associations = 0;
    int max_clients = 0;
    std::string ssid;
    bool open = false;
    void onEvent(std::function<void(arduino_event_id_t, arduino_event_info_t)>) {}
    void persistent(bool) {}
    void setAutoReconnect(bool) {}
    int current_mode = WIFI_OFF;
    bool mode(int value) { current_mode = value; return true; }
    void setSleep(bool) {}
    void begin(const char *, const char *) { associations++; }
    bool softAP(const char *name, const char *password, int, int, int limit) {
        starts++; ssid = name; open = password == nullptr; max_clients = limit;
        return ap_ok;
    }
    bool softAPdisconnect(bool) { stops++; return true; }
    int softAPIP() { return 1; }
    int status() { return status_value; }
};
extern FakeWiFi WiFi;
""")
            (path / "DNSServer.h").write_text("""
#pragma once
#include "Arduino.h"
extern bool dns_ok;
extern bool dns_running;
class DNSServer {
public:
    bool start(int, const char *, int) { dns_running = dns_ok; return dns_ok; }
    void stop() { dns_running = false; }
    void processNextRequest() {}
};
""")
            (path / "WebServer.h").write_text("""
#pragma once
#include <map>
#include "Arduino.h"
enum { HTTP_GET, HTTP_POST };
class WebServer {
public:
    struct Client {
        int address = 1;
        int localIP() { return address; }
    } current_client;
    std::map<std::string, std::function<void()>> handlers;
    std::map<std::string, String> args;
    int status = 0;
    bool running = false;
    String body;
    WebServer(int) {}
    void on(const char *route, int, std::function<void()> handler)
    { handlers[route] = handler; }
    void onNotFound(std::function<void()>) {}
    void begin() { running = true; }
    void stop() { running = false; }
    void handleClient() {}
    Client &client() { return current_client; }
    String arg(const char *key) { return args[key]; }
    void send(int code, const char *, const String &text)
    { status = code; body = text; }
};
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <iostream>
#include "wifi.cpp"

FakeWiFi WiFi;
int sntp_stops = 0;
bool sntp_enabled() { return true; }
void sntp_stop() { sntp_stops++; }
bool dns_ok = true;
bool dns_running = false;
FakeEsp ESP;
int restarts = 0;
uint32_t now = 0;
bool credentials = false;
bool save_ok = true;
int saves = 0;
uint8_t brightness = 100;
bool brightness_save_ok = true;
int brightness_saves = 0;
uint32_t saved_sensitivity = 100, current_sensitivity = 100;
uint32_t saved_duration = 900, current_duration = 900;
bool touch_save_ok = true;
bool dark_wakeup = false, animation_active = false, network_needed = false;
bool lit_wakeup = false;
bool animation_illuminated = false;
bool animation_dark_sleep_wakeup() { return dark_wakeup; }
bool lamp_lit_deep_sleep_wakeup() { return lit_wakeup; }
bool animation_is_active() { return animation_active; }
bool animation_is_illuminated() { return animation_illuminated; }
bool telegram_network_needed() { return network_needed; }
bool ota_due = false;
bool ota_network_needed() { return ota_due; }
bool frequency_ok = true;
bool power_network_frequency() { return frequency_ok; }
void power_idle_frequency() {}
uint8_t selected_animation = 0, preview_animation = 0;
bool preview_active = false, animation_save_ok = true;
void FakeEsp::restart()
{
    assert(!wifi_provisioning_is_active());
    assert(!portal_server.running && !dns_running && !preview_active);
    restarts++;
}
String saved_ssid, saved_password, saved_token, saved_chat;
uint32_t millis() { return now; }
void configTime(int, int, const char *, const char *) {}
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
bool settings_has_wifi_credentials() { return credentials; }
String settings_wifi_ssid() { return "home"; }
String settings_wifi_password() { return ""; }
uint8_t settings_wifi_association_failures() { return 3; }
void settings_set_wifi_association_failures(uint8_t) {}
bool settings_save_network(const char *ssid, const char *password,
    const char *token, const char *chat)
{ saves++; saved_ssid = ssid; saved_password = password;
  saved_token = token; saved_chat = chat; return save_ok; }
uint8_t lamp_get_brightness() { return brightness; }
bool lamp_set_brightness(uint8_t value)
{ brightness_saves++; if (!brightness_save_ok) return false;
  brightness = value; return true; }
uint32_t touch_get_sensitivity() { return current_sensitivity; }
bool touch_set_sensitivity(uint32_t value)
{ if (value < 50 || value > 150) return false;
  current_sensitivity = value; return true; }
void touch_set_long_duration(uint32_t value) { current_duration = value; }
uint32_t settings_touch_sensitivity() { return saved_sensitivity; }
bool settings_set_touch_sensitivity(uint32_t value)
{ if (!touch_save_ok) return false; saved_sensitivity = value; return true; }
uint32_t settings_long_touch_duration() { return saved_duration; }
bool settings_set_long_touch_duration(uint32_t value)
{ if (!touch_save_ok) return false; saved_duration = value; return true; }
uint8_t settings_animation() { return selected_animation; }
uint8_t animation_count() { return 30; }
const char *animation_name(uint8_t) { return "Animace"; }
bool animation_preview_start(uint8_t value)
{ if (value >= 30) return false; preview_active = true;
  preview_animation = value; return true; }
void animation_preview_stop() { preview_active = false; }
bool animation_select(uint8_t value)
{ animation_preview_stop(); if (!animation_save_ok) return false;
  selected_animation = value; return true; }
void event(arduino_event_id_t type)
{ wifi_handle_event(type, {}); }

int main()
{
    assert(wifi_begin());
    now = 200000;
    wifi_update();
    assert(!wifi_provisioning_is_active() && WiFi.starts == 0);
    assert(wifi_start_provisioning());
    assert(WiFi.ssid == "White Love Lamp" && WiFi.open && WiFi.max_clients == 1);
    assert(!wifi_start_provisioning());
    assert(portal_server.handlers.count("/cancel"));
    portal_server.current_client.address = 2;
    portal_server.handlers["/save"]();
    assert(portal_server.status == 403 && saves == 0);
    portal_server.handlers["/touch-preview"]();
    assert(portal_server.status == 403 && current_sensitivity == 100);
    portal_server.handlers["/animation-preview"]();
    assert(portal_server.status == 403 && !preview_active);
    assert(portal_server.handlers.count("/reboot"));
    portal_server.handlers["/reboot"]();
    assert(portal_server.status == 403 && !portal_exit_requested);
    assert(restarts == 0 && wifi_provisioning_is_active());
    assert(portal_server.handlers.count("/manual"));
    portal_server.handlers["/manual"]();
    assert(portal_server.status == 403);
    portal_server.current_client.address = 1;
    portal_server.handlers["/"]();
    assert(portal_server.body.find("href='/manual'") != std::string::npos);
    assert(portal_server.body.find("Uložit a ukončit") != std::string::npos);
    assert(portal_server.body.find("Zrušit") != std::string::npos);
    assert(portal_server.body.find("Pokročilé nastavení") != std::string::npos);
    size_t reboot_button = portal_server.body.find(
        "class='danger' form='reboot-form'>Reboot</button>");
    assert(reboot_button != std::string::npos);
    assert(reboot_button > portal_server.body.find("name='telegram_chat'"));
    assert(portal_server.body.find("</details>", reboot_button) !=
        std::string::npos);
    assert(portal_server.body.find(
        "id='reboot-form' method='post' action='/reboot'") != std::string::npos);
    assert(portal_server.body.find(".danger{margin-top:20px;background:#c62828")
        != std::string::npos);
    assert(portal_server.body.find("The Love Lamp. Developed by Roman Alexandrov")
        != std::string::npos);
    assert(portal_server.body.find("value='100'") != std::string::npos);
    assert(portal_server.body.find("Save brightness") == std::string::npos);
    assert(portal_server.body.find("Obnovit výchozí") != std::string::npos);
    assert(portal_server.body.find("name='long_touch'") != std::string::npos);
    assert(portal_server.body.find("<select id='animation'>") != std::string::npos);
    assert(portal_server.body.find("value='29'") != std::string::npos);
    assert(portal_server.body.find("value='0' selected") != std::string::npos);
    assert(portal_server.body.find("action='/brightness'") == std::string::npos);
    portal_server.handlers["/manual"]();
    assert(portal_server.status == 200);
    assert(portal_server.body.find("href='/'") != std::string::npos);
    std::cout << portal_server.body;
    portal_server.args["animation"] = "29";
    portal_server.handlers["/animation-preview"]();
    assert(portal_server.status == 200 && preview_active);
    assert(preview_animation == 29 && selected_animation == 0);
    portal_server.args["animation"] = "30";
    portal_server.handlers["/animation-preview"]();
    assert(portal_server.status == 400 && preview_active);
    portal_server.handlers["/animation-apply"]();
    assert(portal_server.status == 400 && !preview_active);
    portal_server.args["animation"] = "2";
    portal_server.handlers["/animation-preview"]();
    portal_server.handlers["/animation-stop"]();
    assert(!preview_active && selected_animation == 0);
    portal_server.handlers["/animation-preview"]();
    animation_save_ok = false;
    portal_server.handlers["/animation-apply"]();
    assert(portal_server.status == 500 && !preview_active);
    assert(selected_animation == 0);
    animation_save_ok = true;
    portal_server.handlers["/animation-apply"]();
    assert(portal_server.status == 200 && selected_animation == 2);
    portal_server.handlers["/"]();
    assert(portal_server.body.find("value='2' selected") != std::string::npos);
    portal_server.handlers["/animation-preview"]();
    const char *invalid[] = {"", "-1", "101", "1.5", "50x", "1000"};
    for (const char *value : invalid) {
        portal_server.args["brightness"] = value;
        portal_server.handlers["/save"]();
        assert(portal_server.status == 400 && brightness_saves == 0 && saves == 0);
    }
    portal_server.args["brightness"] = "100";
    portal_server.args["sensitivity"] = "150";
    portal_server.handlers["/touch-preview"]();
    assert(portal_server.status == 200 && current_sensitivity == 150);
    assert(saved_sensitivity == 100 && wifi_provisioning_is_active());
    portal_server.args["sensitivity"] = "151";
    portal_server.handlers["/touch-preview"]();
    assert(portal_server.status == 400 && current_sensitivity == 150);
    portal_server.args["sensitivity"] = "150";
    portal_server.args["long_touch"] = "5000";
    portal_server.handlers["/save"]();
    assert(portal_server.status == 400 && saves == 0);
    portal_server.args["long_touch"] = "1200";
    portal_server.handlers["/animation-preview"]();
    assert(preview_active);
    now += 119999;
    wifi_update();
    assert(wifi_provisioning_is_active());
    now++;
    wifi_update();
    assert(!wifi_provisioning_is_active() && current_sensitivity == 100);
    assert(!preview_active && selected_animation == 2);
    assert(wifi_start_provisioning());
    event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    portal_server.handlers["/animation-preview"]();
    assert(preview_active);
    now += 120001;
    wifi_update();
    assert(wifi_provisioning_is_active());
    event(ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
    wifi_update();
    assert(!wifi_provisioning_is_active() && !preview_active);
    assert(wifi_start_provisioning());
    event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    event(ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    portal_server.handlers["/animation-preview"]();
    portal_server.handlers["/cancel"]();
    assert(saves == 0 && portal_server.status == 200 && !preview_active);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    save_ok = false;
    portal_server.handlers["/save"]();
    assert(portal_server.status == 500 && wifi_provisioning_is_active());
    save_ok = true;
    brightness_save_ok = false;
    portal_server.args["brightness"] = "50";
    portal_server.handlers["/save"]();
    assert(portal_server.status == 500 && brightness == 100);
    assert(wifi_provisioning_is_active());
    brightness_save_ok = true;
    portal_server.args["telegram_chat"] = "new-chat";
    portal_server.handlers["/animation-preview"]();
    portal_server.handlers["/save"]();
    assert(portal_server.status == 200 && brightness == 50 && !preview_active);
    assert(saved_sensitivity == 150 && saved_duration == 1200);
    assert(current_sensitivity == 150 && current_duration == 1200);
    assert(saved_chat == "new-chat" && saved_ssid.empty());
    assert(saved_password.empty() && saved_token.empty() && !portal_reconnect);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active() && WiFi.associations == 0);
    assert(wifi_start_provisioning());
    portal_server.args["telegram_chat"] = "";
    portal_server.args["brightness"] = "0";
    portal_server.handlers["/save"]();
    assert(portal_server.status == 200 && brightness == 0 && !portal_reconnect);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active() && WiFi.associations == 0);
    assert(wifi_start_provisioning());
    portal_server.handlers["/"]();
    assert(portal_server.body.find("value='0'") != std::string::npos);
    credentials = true;
    portal_server.args["wifi_password"] = "new-password";
    portal_server.handlers["/save"]();
    assert(portal_server.status == 200 && saved_password == "new-password");
    assert(saved_chat.empty() && saved_ssid.empty() && portal_reconnect);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active() && WiFi.associations == 1);
    assert(wifi_start_provisioning());
    portal_server.args["animation"] = "2";
    portal_server.handlers["/animation-preview"]();
    assert(preview_active);
    int saves_before_reboot = saves;
    portal_server.handlers["/reboot"]();
    assert(portal_server.status == 200 && restarts == 0);
    assert(wifi_provisioning_is_active() && saves == saves_before_reboot);
    now += 249;
    wifi_update();
    assert(restarts == 0 && wifi_provisioning_is_active());
    now++;
    wifi_update();
    assert(restarts == 1 && !wifi_provisioning_is_active());
    assert(saves == saves_before_reboot && WiFi.associations == 1);
    WiFi.ap_ok = false;
    assert(!wifi_start_provisioning());
    assert(!wifi_provisioning_is_active());
    WiFi.ap_ok = true;
    dns_ok = false;
    assert(!wifi_start_provisioning());
    assert(!wifi_provisioning_is_active());
    credentials = true;
    dark_wakeup = true;
    animation_active = true;
    animation_illuminated = false;
    network_needed = true;
    association_pending = false;
    next_association_attempt_at = 0;
    int associations = WiFi.associations;
    assert(wifi_begin() && WiFi.current_mode == WIFI_OFF);
    wifi_update();
    assert(WiFi.associations == associations);
    animation_illuminated = true;
    network_needed = false;
    wifi_update();
    assert(WiFi.associations == associations);
    network_needed = true;
    wifi_update();
    assert(WiFi.associations == associations + 1);
    association_pending = false;
    animation_active = false;
    network_needed = false;
    wifi_update();
    assert(WiFi.associations == associations + 2);
    association_pending = false;
    assert(wifi_stop_for_sleep());
    wifi_defer_after_light_sleep();
    associations = WiFi.associations;
    wifi_update();
    assert(WiFi.associations == associations);
    ota_due = true;
    wifi_update();
    assert(WiFi.associations == associations + 1);
    ota_due = false;
    association_pending = false;
    assert(wifi_stop_for_sleep());
    wifi_defer_after_light_sleep();
    associations = WiFi.associations;
    wifi_update();
    assert(WiFi.associations == associations);
    network_needed = true;
    wifi_update();
    assert(WiFi.associations == associations + 1);
    association_pending = false;
    network_needed = false;
    lit_wakeup = true;
    assert(wifi_begin() && WiFi.current_mode == WIFI_OFF);
    associations = WiFi.associations;
    wifi_update();
    assert(WiFi.associations == associations);
    network_needed = true;
    wifi_update();
    assert(WiFi.associations == associations + 1);
    association_pending = false;
    frequency_ok = false;
    associations = WiFi.associations;
    next_association_attempt_at = 0;
    wifi_update();
    assert(WiFi.associations == associations);
    assert(!wifi_start_provisioning());
    now += 29999;
    wifi_update();
    assert(WiFi.associations == associations);
    frequency_ok = true;
    now++;
    wifi_update();
    assert(WiFi.associations == associations + 1);
    dns_ok = true;
    assert(wifi_start_provisioning());
    portal_server.handlers["/animation-preview"]();
    assert(preview_active && dns_running && portal_server.running);
    assert(wifi_stop_for_demo());
    assert(!wifi_provisioning_is_active() && !preview_active);
    assert(!dns_running && !portal_server.running);
    assert(WiFi.current_mode == WIFI_OFF && sntp_stops == 1);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "wifi_test")],
                check=True,
            )
            result = subprocess.run(
                [str(path / "wifi_test")], check=True, capture_output=True,
                text=True,
            )
            parser = ManualTextParser()
            parser.feed(result.stdout)
            expected = (
                "Uživatelská příručka\n\n"
                "Jak lampičku rozsvítím?\n"
                "Krátce se dotkni dotykového tlačítka. Každý další dotyk "
                "přepne světlo: teplé → studené → obě barvy → vypnuto - "
                "a takhle dokola.\n\n"
                "Jak Romanovi pošlu vzkaz, že na něj myslím?\n"
                "Podrž dotykové tlačítko asi jednu sekundu a pak ho pusť. "
                "Lampička dvakrát jemně zabliká teplým světlem, aby ti dala "
                "vědět, že dotyk rozpoznala a milý vzkaz už letí Romanovi. "
                "Takto můžeš poslat vzkaz, ať je lampička vypnutá, svítí, "
                "hraje světlem, nabíjí se nebo má otevřené nastavení.\n\n"
                "Co znamená, když lampička najednou sama začne hrát světlem?\n"
                "To znamená, že Roman na tebe myslí =) Tomu se říká "
                "světelná animace — je mnohem delší než krátká bliknutí, "
                "kterými lampička potvrzuje dotyk nebo otevření nastavení.\n"
                "Nejprve bude animace svítit tři minuty, pak lampička na dvě "
                "minuty zhasne. Potom bude střídat minutu animace a dvě "
                "minuty tmy, dokud ji nezastavíš, nejdéle však 12 hodin.\n\n"
                "Mohu světelnou animaci zastavit?\n"
                "Ovšem! Kdykoli se krátce dotkni dotykového tlačítka a "
                "animace se zastaví. Když místo krátkého dotyku podržíš "
                "tlačítko asi jednu sekundu, animace se zastaví a lampička "
                "zároveň pošle Romanovi vzkaz, že na něj myslíš =)\n"
                "Dotknout se tlačítka můžeš i během tmavé pauzy. Pokud "
                "lampička hned nezareaguje, zkus dotyk zopakovat. Po "
                "zastavení animace lampička se vždycky vrátí do původního "
                "stavu: pokud předtím svítila studeným světlem, bude zase "
                "svítit studeně; pokud byla vypnutá, zase se vypne.\n\n"
                "Co je ukázkový režim?\n"
                "Příkaz /demo v Telegramu spustí vybranou animaci bez "
                "plánovaných přestávek. Během ukázky je Wi-Fi vypnutá. "
                "Dotyk ukázku zastaví a obnoví předchozí stav lampičky. "
                "Po restartu se ukázka znovu nespustí.\n\n"
                "Jak otevřu Nastavení?\n"
                "Dotkni se dotykového tlačítka a podrž ho dokud lampička "
                "dvakrát rychle studeně neblikne. V telefonu se pak připoj "
                "k Wi-Fi White Love Lamp. Automatický se otevře stránka - "
                "občas to může nějakou dobu trvat. Pokud se stránka neotevře "
                "sama, napiš do prohlížeče 192.168.4.1. Když se nikdo "
                "nepřipojí, Nastavení se po dvou minutách automaticky "
                "zavře.\n\n"
                "Jak změním jas nebo světelnou animaci?\n"
                "V Nastavení uprav jas a klepni na Uložit a ukončit. "
                "V Pokročilém nastavení si můžeš vybrat takovou světelnou "
                "animaci, kterou chceš aby ti ukazovala, že Roman na tebe "
                "myslí. Animaci můžeš nejdřív vyzkoušet tlačítkem Přehrát. "
                "Když se ti bude líbit, klepni na Použít.\n"
                "Při nulovém jasu neuvidíš světlo, animaci ani potvrzovací "
                "bliknutí.\n\n"
                "Jak poznám vybitou baterii?\n"
                "Světlo může slábnout a lampička nemusí reagovat na dotyk. "
                "Při velmi nízkém napětí se může také sama vypnout. Stačí ji "
                "připojit k nabíječce 5V, napříklád kterou nabijíš mobil.\n\n"
                "Co znamenají kontrolky nabíjení?\n"
                "Kontrolky nabíjení jsou vidět zespodu lampičky, nejlépe "
                "když je vypnutá.\n"
                "🔴 Červená: baterie se nabíjí.\n"
                "🟢 Zelená: baterie je plně nabitá a nabíjení skončilo.\n\n\n"
                "S láskou, Roman 💛"
            )
            self.assertEqual(parser.text, expected)


if __name__ == "__main__":
    unittest.main()
