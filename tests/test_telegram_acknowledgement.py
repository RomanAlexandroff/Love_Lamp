import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class TelegramAcknowledgementTests(unittest.TestCase):
    def test_worker_sends_and_retries_acknowledgements(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "freertos").mkdir()
            for name in ("telegram.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
class String : public std::string {
public:
    using std::string::string;
    String(const std::string &value) : std::string(value) {}
    String(uint32_t value) : std::string(std::to_string(value)) {}
    String(long long value) : std::string(std::to_string(value)) {}
    bool isEmpty() const { return empty(); }
};
#define RTC_DATA_ATTR
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
uint32_t millis();
uint32_t esp_random();
inline void delay(uint32_t) {}
extern int restarts;
struct FakeEsp { void restart() { ++restarts; } };
inline FakeEsp ESP;
""")
            (path / "ArduinoJson.h").write_text("""
#pragma once
#include "Arduino.h"
#include <vector>
struct FakeUpdate { int id; long long chat; const char *text; };
extern std::vector<FakeUpdate> updates;
struct DeserializationError { operator bool() const { return false; } };
struct JsonArray;
struct JsonObject;
struct JsonValue {
    int kind = 0;
    size_t index = 0;
    JsonValue operator[](const char *key) const {
        if (std::string(key) == "ok") return {1, index};
        if (std::string(key) == "result") return {2, index};
        if (std::string(key) == "update_id") return {3, index};
        if (std::string(key) == "message") return {4, index};
        if (std::string(key) == "chat") return {5, index};
        if (std::string(key) == "id") return {6, index};
        if (std::string(key) == "text") return {7, index};
        return {};
    }
    template <typename T> T as() const { return T(); }
    template <typename T> bool is() const { return true; }
    bool isNull() const { return kind == 0; }
    int operator|(int value) const {
        return kind == 3 ? updates[index].id : value;
    }
    const char *operator|(const char *value) const {
        return kind == 7 ? updates[index].text : value;
    }
};
template <> inline bool JsonValue::as<bool>() const { return true; }
template <> inline long long JsonValue::as<long long>() const {
    return updates[index].chat;
}
struct JsonObject : JsonValue {
    JsonObject &operator=(const JsonValue &value) {
        kind = value.kind; index = value.index; return *this;
    }
};
struct JsonArray {
    size_t size() const { return updates.size(); }
    JsonObject operator[](size_t index) const {
        JsonObject object; object.index = index; object.kind = 8; return object;
    }
};
template <> inline JsonArray JsonValue::as<JsonArray>() const { return {}; }
struct JsonDocument {
    JsonValue operator[](const char *key) const { return JsonValue{}[key]; }
};
inline DeserializationError deserializeJson(JsonDocument &, const String &)
{ return {}; }
""")
            (path / "WiFi.h").write_text("""
#pragma once
#include "Arduino.h"
enum { WL_CONNECTED = 1 };
struct FakeWiFi {
    int state = WL_CONNECTED;
    int status() { return state; }
    String SSID() { return "Home Wi-Fi"; }
    long RSSI() { return -57; }
};
extern FakeWiFi WiFi;
""")
            (path / "WiFiClientSecure.h").write_text("""
#pragma once
struct WiFiClientSecure {
    void setTimeout(int) {}
    void setHandshakeTimeout(int) {}
    void useBuiltinCACertBundle() {}
};
""")
            (path / "HTTPClient.h").write_text("""
#pragma once
#include "Arduino.h"
#include "WiFiClientSecure.h"
constexpr int HTTP_CODE_OK = 200;
extern int http_status;
extern int posts;
extern bool post_fails;
extern String last_body;
void observe_post(const String &body);
struct HTTPClient {
    bool begin(WiFiClientSecure &, const String &) { return true; }
    void setTimeout(int) {}
    int GET() { return http_status; }
    void addHeader(const char *, const char *) {}
    int POST(const String &body) {
        posts++; last_body = body; observe_post(body);
        return post_fails ? 500 : http_status;
    }
    String getString() { return "{}"; }
    void end() {}
};
""")
            (path / "esp_rtc_time.h").write_text("""
#pragma once
#include <cstdint>
uint64_t esp_rtc_get_time_us();
""")
            (path / "freertos" / "FreeRTOS.h").write_text("""
#pragma once
#include <cstdint>
using BaseType_t = int;
constexpr int pdTRUE = 1, pdFALSE = 0, pdPASS = 1, portMAX_DELAY = -1;
#define pdMS_TO_TICKS(x) (x)
""")
            (path / "freertos" / "queue.h").write_text("""
#pragma once
#include <cstring>
#include <deque>
#include <vector>
#include "FreeRTOS.h"
struct Queue {
    size_t size;
    std::deque<std::vector<unsigned char>> entries;
};
using QueueHandle_t = Queue *;
inline QueueHandle_t xQueueCreate(size_t, size_t size) { return new Queue{size}; }
inline int xQueueSend(Queue *q, const void *value, int) {
    if (q->entries.size() == 8) return pdFALSE;
    auto p = static_cast<const unsigned char *>(value);
    q->entries.emplace_back(p, p + q->size);
    return pdTRUE;
}
inline int xQueueReceive(Queue *q, void *value, int) {
    if (q->entries.empty()) return pdFALSE;
    std::memcpy(value, q->entries.front().data(), q->size);
    q->entries.pop_front();
    return pdTRUE;
}
inline int xQueuePeek(Queue *q, void *value, int) {
    if (q->entries.empty()) return pdFALSE;
    std::memcpy(value, q->entries.front().data(), q->size);
    return pdTRUE;
}
inline int xQueueOverwrite(Queue *q, const void *value) {
    q->entries.clear();
    return xQueueSend(q, value, 0);
}
inline size_t uxQueueMessagesWaiting(Queue *q) { return q->entries.size(); }
inline void vQueueDelete(Queue *q) { delete q; }
""")
            (path / "freertos" / "semphr.h").write_text("""
#pragma once
#include "FreeRTOS.h"
using SemaphoreHandle_t = int *;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new int(0); }
inline SemaphoreHandle_t xSemaphoreCreateBinary() { return new int(0); }
inline int xSemaphoreTake(SemaphoreHandle_t, int) { return pdTRUE; }
inline int xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }
inline void vSemaphoreDelete(SemaphoreHandle_t value) { delete value; }
""")
            (path / "freertos" / "task.h").write_text("""
#pragma once
#include "FreeRTOS.h"
struct StopWorker {};
inline void vTaskDelay(int) { throw StopWorker(); }
inline int xTaskCreate(void (*)(void *), const char *, int, void *, int, void *)
{ return pdPASS; }
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <ctime>
time_t fake_time(time_t *);
#define time fake_time
#include "telegram.cpp"
#undef time
FakeWiFi WiFi;
std::vector<FakeUpdate> updates;
time_t clock_now = 1700000000;
time_t fake_time(time_t *) { return clock_now; }
int http_status = 200;
int posts = 0;
bool post_fails = false;
String last_body;
uint32_t now = 100;
uint32_t acknowledgements = 0;
bool fail_persistence = false;
bool fail_offset = false;
int errors = 0;
t_lamp_mode mode = lamp_mode_off;
bool animated = false, feedback = false;
bool illuminated = true;
bool dark_wakeup = false;
bool lit_wakeup = false;
bool animation_dark_sleep_wakeup() { return dark_wakeup; }
bool lamp_lit_deep_sleep_wakeup() { return lit_wakeup; }
bool power_deep_sleep_wakeup() { return dark_wakeup || lit_wakeup; }
uint8_t brightness = 75;
uint32_t offset = 0;
String pending_reply;
int restarts = 0;
uint32_t millis() { return now; }
uint32_t esp_random() { return 0; }
uint64_t esp_rtc_get_time_us() { return static_cast<uint64_t>(now) * 1000; }
void diagnostics_log(t_diagnostic_level level, const char *, const char *, ...)
{ if (level == diagnostic_error) errors++; }
bool settings_has_telegram_credentials() { return true; }
String settings_telegram_token() { return "token"; }
String settings_telegram_chat_id() { return "123"; }
bool settings_telegram_updates_initialized() { return true; }
void settings_set_telegram_updates_initialized(bool) {}
uint32_t settings_last_telegram_update_id() { return offset; }
void settings_set_last_telegram_update_id(uint32_t value)
{ if (!fail_offset) offset = value; }
String settings_pending_reply() { return pending_reply; }
bool settings_append_pending_reply(const char *text)
{ if (fail_persistence) return false; pending_reply = text; return true; }
void settings_clear_pending_reply() { pending_reply = ""; }
uint32_t settings_pending_acknowledgements() { return acknowledgements; }
bool settings_add_acknowledgement()
{ if (fail_persistence) return false; acknowledgements++; return true; }
bool settings_remove_acknowledgement()
{ if (fail_persistence || acknowledgements == 0) return false;
  acknowledgements--; return true; }
t_lamp_mode lamp_get_mode() { return mode; }
uint8_t lamp_get_brightness() { return brightness; }
bool animation_is_active() { return animated; }
bool animation_is_illuminated() { return illuminated; }
bool animation_feedback_is_active() { return feedback; }
bool ota_demo_ok = true, ota_demo_pending = false;
bool check_demo_confirmation = false;
int demo_confirmations = 0;
void observe_post(const String &body)
{
    if (!check_demo_confirmation) return;
    assert(body == "chat_id=123&text=Demo%20command%20received."
                   "%20Starting%20demo%20mode.");
    assert(ota_demo_pending && !telegram_demo_requested() && offset == 17);
    demo_confirmations++;
}
bool ota_request_demo()
{ if (!ota_demo_ok) return false; ota_demo_pending = true; return true; }
void ota_demo_finished() { ota_demo_pending = false; }
void worker_once()
{
    last_poll_at = now;
    try { telegram_worker(nullptr); } catch (const StopWorker &) {}
}

int main()
{
    assert(telegram_begin());
    telegram_update(false);
    assert(telegram_send_animation_acknowledgement());
    worker_once();
    assert(acknowledgements == 1 && posts == 0);
    telegram_update(true);
    http_status = 500;
    worker_once();
    assert(acknowledgements == 1 && posts == 1);
    assert(telegram_prepare_sleep(false));
    telegram_cancel_sleep();
    assert(last_body == "chat_id=123&text=Ivanka%20si%20v%C5%A1imla%20"
                        "tv%C3%A9ho%20projevu");
    now += 29999;
    worker_once();
    assert(posts == 1 && acknowledgements == 1);
    now++;
    http_status = 200;
    worker_once();
    assert(posts == 2 && acknowledgements == 0);
    assert(telegram_send_animation_acknowledgement());
    assert(telegram_send_animation_acknowledgement());
    worker_once();
    assert(acknowledgements == 1 && posts == 3);
    assert(!telegram_prepare_sleep(false));
    worker_once();
    assert(acknowledgements == 0 && posts == 4);
    fail_persistence = true;
    assert(telegram_send_animation_acknowledgement());
    worker_once();
    assert(errors == 1 && acknowledgements == 0);
    fail_persistence = false;

    telegram_update(false);
    assert(telegram_send_affectionate_message());
    worker_once();
    assert(!pending_reply.isEmpty());
    int posts_before_reply = posts;
    telegram_update(true);
    post_fails = true;
    worker_once();
    assert(posts == posts_before_reply + 1 && !pending_reply.isEmpty());
    post_fails = false;
    now += 30000;
    assert(!telegram_prepare_sleep(false));
    worker_once();
    assert(posts == posts_before_reply + 2 && pending_reply.isEmpty());

    updates = {{10, 123, "/status"}};
    assert(telegram_poll_updates(false));
    assert(offset == 11);
    assert(last_body.find(String("chat_id=123&text=Firmware%3A%20") +
        lamp_config::firmware_version) == 0);
    assert(last_body.find("System%20time%3A%202023-11-14%2022%3A13%3A20%20UTC")
        != String::npos);
    assert(last_body.find("Wi-Fi%20SSID%3A%20Home%20Wi-Fi") != String::npos);
    assert(last_body.find("Wi-Fi%20signal%3A%20-57%20dBm") != String::npos);
    assert(last_body.find("Battery%3A") == String::npos);
    assert(last_body.find("Lights%3A%20off") != String::npos);
    assert(last_body.find("Brightness%3A%2075%25") != String::npos);
    assert(uxQueueMessagesWaiting(incoming_queue) == 0);

    const t_lamp_mode modes[] = {lamp_mode_warm, lamp_mode_cold, lamp_mode_mixed};
    const char *labels[] = {"warm", "cold", "mix"};
    for (int i = 0; i < 3; i++) {
        mode = modes[i];
        telegram_update(true);
        assert(telegram_send_device_status());
        assert(last_body.find(String("Lights%3A%20") + labels[i]) != String::npos);
    }
    animated = true;
    telegram_update(true);
    assert(telegram_send_device_status());
    assert(last_body.find("Lights%3A%20running%20the%20animation") != String::npos);
    clock_now = 0;
    assert(telegram_send_device_status());
    assert(last_body.find("System%20time%3A%20unavailable") != String::npos);
    clock_now = 1700000000;

    updates = {{11, 999, "/status"}, {12, 123, "/unknown"},
               {13, 123, "/ota"}, {14, 123, "hello"}};
    int previous_posts = posts;
    assert(telegram_poll_updates(false));
    assert(offset == 15 && posts == previous_posts + 1);
    assert(uxQueueMessagesWaiting(ota_queue) == 1);
    assert(uxQueueMessagesWaiting(incoming_queue) == 1);

    updates = {{15, 999, "/demo"}};
    int posts_before_demo = posts;
    assert(telegram_poll_updates(false));
    assert(!telegram_demo_requested() && !ota_demo_pending && offset == 16 &&
        posts == posts_before_demo);
    updates = {{16, 123, "/demo"}, {17, 123, "after demo"}};
    ota_demo_ok = false;
    assert(telegram_poll_updates(false));
    assert(!telegram_demo_requested() && offset == 16);
    ota_demo_ok = true;
    fail_offset = true;
    assert(!telegram_poll_updates(false));
    assert(!telegram_demo_requested() && !ota_demo_pending && offset == 16 &&
        posts == posts_before_demo);
    fail_offset = false;
    check_demo_confirmation = true;
    post_fails = true;
    assert(telegram_poll_updates(false));
    assert(telegram_demo_requested() && ota_demo_pending && offset == 17);
    assert(demo_confirmations == 1);
    telegram_demo_finished();
    ota_demo_finished();
    offset = 16;
    post_fails = false;
    updates = {{16, 123, "/demo"},
               {17, 123, "after demo"}};
    assert(telegram_poll_updates(false));
    assert(telegram_demo_requested() && ota_demo_pending && offset == 17);
    assert(demo_confirmations == 2);
    assert(uxQueueMessagesWaiting(incoming_queue) == 1);
    check_demo_confirmation = false;
    telegram_demo_finished();
    ota_demo_finished();
    offset = 15;

    updates = {{40, 999, "/reboot"}};
    assert(telegram_poll_updates(false));
    assert(restarts == 0);
    updates = {{41, 123, "/reboot"}};
    int reboot_posts = posts;
    assert(telegram_poll_updates(false));
    assert(restarts == 1 && posts == reboot_posts + 1 && offset == 42);
    offset = 15;

    updates = {{15, 123, "/status"}};
    post_fails = true;
    assert(telegram_poll_updates(false));
    assert(offset == 15);
    post_fails = false;
    assert(telegram_poll_updates(false));
    assert(offset == 16);

    // A due poll must wait through a dark phase, then run in the light.
    updates = {{16, 123, "hello"}};
    animated = true;
    illuminated = false;
    telegram_update(true);
    last_poll_at = now - lamp_config::telegram_poll_interval_ms;
    try { telegram_worker(nullptr); } catch (const StopWorker &) {}
    assert(offset == 16);
    illuminated = true;
    telegram_update(true);
    try { telegram_worker(nullptr); } catch (const StopWorker &) {}
    assert(offset == 17);

    // A dark-sleep wake retains the remaining poll interval.
    now = 1000;
    dark_wakeup = true;
    next_poll_us = esp_rtc_get_time_us() + 200000000;
    assert(telegram_begin());
    assert(!telegram_network_needed());
    telegram_update(true);
    try { telegram_worker(nullptr); } catch (const StopWorker &) {}
    assert(millis() - last_poll_at < lamp_config::telegram_poll_interval_ms);
    now += 200000;
    assert(telegram_network_needed());
    poll_attempted = true;
    assert(!telegram_prepare_sleep(true));
    assert(telegram_sleep_interval_us() == 600000000);

    // An overdue poll stays due during offline sleep, without a 30-second
    // timer. Repeated wakes must still allow a poll as soon as Wi-Fi returns.
    dark_wakeup = false;
    lit_wakeup = true;
    assert(pending_reply.isEmpty() && acknowledgements == 0);
    for (int i = 0; i < 2; i++) {
        telegram_update(false);
        assert(telegram_prepare_sleep(false));
        assert(telegram_sleep_interval_us() == 600000000);
        telegram_cancel_sleep();
        now += 600000;
        assert(telegram_begin());
        assert(telegram_network_needed());
        telegram_update(false);
        try { telegram_worker(nullptr); } catch (const StopWorker &) {}
        assert(offset == 17);
    }
    updates = {{17, 123, "hello"}};
    telegram_update(true);
    try { telegram_worker(nullptr); } catch (const StopWorker &) {}
    assert(offset == 18);
    assert(next_poll_us > esp_rtc_get_time_us());
    next_poll_us = esp_rtc_get_time_us() + 200000000;
    assert(telegram_begin());
    assert(telegram_sleep_interval_us() == 200000000);
    now += 200000;
    assert(telegram_network_needed());
    assert(!telegram_prepare_sleep(true));
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "telegram_test")],
                check=True,
            )
            subprocess.run([str(path / "telegram_test")], check=True)


if __name__ == "__main__":
    unittest.main()
