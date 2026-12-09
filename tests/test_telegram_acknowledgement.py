import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class TelegramAcknowledgementTests(unittest.TestCase):
    def test_worker_sends_and_retries_acknowledgements(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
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
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_5 = 5 };
""")
            (path / "ArduinoJson.h").write_text("""
#pragma once
#include "Arduino.h"
struct DeserializationError { operator bool() const { return false; } };
struct JsonArray;
struct JsonObject;
struct JsonValue {
    JsonValue operator[](const char *) const { return {}; }
    template <typename T> T as() const { return T(); }
    template <typename T> bool is() const { return true; }
    bool isNull() const { return true; }
    int operator|(int value) const { return value; }
    const char *operator|(const char *value) const { return value; }
};
template <> inline bool JsonValue::as<bool>() const { return true; }
struct JsonObject : JsonValue {
    JsonObject &operator=(const JsonValue &) { return *this; }
};
struct JsonArray {
    size_t size() const { return 0; }
    JsonObject operator[](size_t) const { return {}; }
};
struct JsonDocument {
    JsonValue operator[](const char *) const { return {}; }
};
inline DeserializationError deserializeJson(JsonDocument &, const String &)
{ return {}; }
""")
            (path / "WiFi.h").write_text("""
#pragma once
enum { WL_CONNECTED = 1 };
struct FakeWiFi {
    int state = WL_CONNECTED;
    int status() { return state; }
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
extern String last_body;
struct HTTPClient {
    bool begin(WiFiClientSecure &, const String &) { return true; }
    void setTimeout(int) {}
    int GET() { return http_status; }
    void addHeader(const char *, const char *) {}
    int POST(const String &body) { posts++; last_body = body; return http_status; }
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
inline size_t uxQueueMessagesWaiting(Queue *q) { return q->entries.size(); }
inline void vQueueDelete(Queue *q) { delete q; }
""")
            (path / "freertos" / "semphr.h").write_text("""
#pragma once
#include "FreeRTOS.h"
using SemaphoreHandle_t = int *;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new int(0); }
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
#include "telegram.cpp"
FakeWiFi WiFi;
int http_status = 200;
int posts = 0;
String last_body;
uint32_t now = 100;
uint32_t acknowledgements = 0;
bool fail_persistence = false;
int errors = 0;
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
uint32_t settings_last_telegram_update_id() { return 0; }
void settings_set_last_telegram_update_id(uint32_t) {}
String settings_pending_reply() { return ""; }
bool settings_append_pending_reply(const char *) { return true; }
void settings_clear_pending_reply() {}
uint32_t settings_pending_acknowledgements() { return acknowledgements; }
bool settings_add_acknowledgement()
{ if (fail_persistence) return false; acknowledgements++; return true; }
bool settings_remove_acknowledgement()
{ if (fail_persistence || acknowledgements == 0) return false;
  acknowledgements--; return true; }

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
    assert(uxQueueMessagesWaiting(reply_result_queue) == 0);
    telegram_update(true);
    http_status = 500;
    worker_once();
    assert(acknowledgements == 1 && posts == 1);
    assert(telegram_prepare_sleep(false));
    telegram_cancel_sleep();
    assert(last_body == "chat_id=123&text=Your%20sign%20of%20affection%20"
                        "has%20been%20noticed");
    now += 29999;
    worker_once();
    assert(posts == 1 && acknowledgements == 1);
    now++;
    http_status = 200;
    worker_once();
    assert(posts == 2 && acknowledgements == 0);
    assert(uxQueueMessagesWaiting(reply_result_queue) == 0);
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
    assert(uxQueueMessagesWaiting(reply_result_queue) == 0);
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
