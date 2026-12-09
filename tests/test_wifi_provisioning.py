import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class WifiProvisioningTests(unittest.TestCase):
    def test_manual_portal_lifecycle(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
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
    bool isEmpty() const { return empty(); }
};
uint32_t millis();
void configTime(int, int, const char *, const char *);
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_5 = 5 };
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
    int max_clients = 0;
    std::string ssid;
    bool open = false;
    void onEvent(std::function<void(arduino_event_id_t, arduino_event_info_t)>) {}
    void persistent(bool) {}
    void setAutoReconnect(bool) {}
    bool mode(int) { return true; }
    void setSleep(bool) {}
    void begin(const char *, const char *) {}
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
class DNSServer {
public:
    bool start(int, const char *, int) { return dns_ok; }
    void stop() {}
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
    String body;
    WebServer(int) {}
    void on(const char *route, int, std::function<void()> handler)
    { handlers[route] = handler; }
    void onNotFound(std::function<void()>) {}
    void begin() {}
    void stop() {}
    void handleClient() {}
    Client &client() { return current_client; }
    String arg(const char *key) { return args[key]; }
    void send(int code, const char *, const String &text)
    { status = code; body = text; }
};
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "wifi.cpp"

FakeWiFi WiFi;
bool dns_ok = true;
uint32_t now = 0;
bool credentials = false;
bool save_ok = true;
int saves = 0;
uint32_t millis() { return now; }
void configTime(int, int, const char *, const char *) {}
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
bool settings_has_wifi_credentials() { return credentials; }
String settings_wifi_ssid() { return "home"; }
String settings_wifi_password() { return ""; }
uint8_t settings_wifi_association_failures() { return 3; }
void settings_set_wifi_association_failures(uint8_t) {}
bool settings_save_network(const char *, const char *, const char *, const char *)
{ saves++; return save_ok; }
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
    portal_server.current_client.address = 1;
    portal_server.handlers["/"]();
    assert(portal_server.body.find("Save and exit") != std::string::npos);
    assert(portal_server.body.find("Cancel") != std::string::npos);
    now += 119999;
    wifi_update();
    assert(wifi_provisioning_is_active());
    now++;
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    now += 120001;
    wifi_update();
    assert(wifi_provisioning_is_active());
    event(ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    event(ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    portal_server.handlers["/cancel"]();
    assert(saves == 0 && portal_server.status == 200);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active());
    assert(wifi_start_provisioning());
    save_ok = false;
    portal_server.handlers["/save"]();
    assert(portal_server.status == 400 && wifi_provisioning_is_active());
    save_ok = true;
    portal_server.handlers["/save"]();
    assert(portal_server.status == 200);
    now += 250;
    wifi_update();
    assert(!wifi_provisioning_is_active());
    WiFi.ap_ok = false;
    assert(!wifi_start_provisioning());
    assert(!wifi_provisioning_is_active());
    WiFi.ap_ok = true;
    dns_ok = false;
    assert(!wifi_start_provisioning());
    assert(!wifi_provisioning_is_active());
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "wifi_test")],
                check=True,
            )
            subprocess.run([str(path / "wifi_test")], check=True)


if __name__ == "__main__":
    unittest.main()
