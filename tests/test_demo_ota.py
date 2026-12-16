import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class DemoOtaTests(unittest.TestCase):
    def test_demo_interrupts_download_before_update_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            for name in ("ota.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            for folder in ("freertos", "mbedtls"):
                (path / folder).mkdir()
            (path / "Arduino.h").write_text("""
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
using std::min;
using String = std::string;
#define RTC_DATA_ATTR
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
inline void delay(uint32_t) { std::this_thread::yield(); }
struct FakeEsp {
    uint32_t getFreeSketchSpace() { return 100000; }
    void restart() { ++restarts; }
    int restarts = 0;
};
extern FakeEsp ESP;
""")
            (path / "ArduinoJson.h").write_text("""
#pragma once
#include "Arduino.h"
struct DeserializationError { operator bool() const { return false; } };
struct JsonObjectConst;
struct JsonValue {
    JsonValue operator[](const char *) const { return {}; }
    template <typename T> T as() const { return {}; }
    bool operator!=(int) const { return false; }
    bool operator|(bool value) const { return value; }
    unsigned operator|(int value) const { return value; }
    const char *operator|(const char *value) const { return value; }
};
struct JsonObjectConst : JsonValue {
    JsonObjectConst &operator=(const JsonValue &) { return *this; }
    bool isNull() const { return false; }
};
struct JsonDocument { JsonValue operator[](const char *) const { return {}; } };
template <typename T>
DeserializationError deserializeJson(JsonDocument &, T &) { return {}; }
""")
            (path / "WiFi.h").write_text("#pragma once\n")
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
constexpr int HTTP_CODE_OK = 200, HTTPC_STRICT_FOLLOW_REDIRECTS = 0;
extern std::atomic<bool> checked, stream_ready;
struct NetworkClient {
    size_t available() { checked = true; return stream_ready ? 8 : 0; }
    int readBytes(uint8_t *buffer, size_t count) {
        std::memset(buffer, 0, count); return count;
    }
};
struct HTTPClient {
    NetworkClient stream;
    bool begin(WiFiClientSecure &, const String &) { return true; }
    void setFollowRedirects(int) {}
    void setTimeout(int) {}
    int GET() { return HTTP_CODE_OK; }
    int getSize() { return 8; }
    NetworkClient *getStreamPtr() { return &stream; }
    NetworkClient &getStream() { return stream; }
    bool connected() { return true; }
    void end() {}
};
""")
            (path / "Update.h").write_text("""
#pragma once
#include <cstdint>
#include <cstddef>
constexpr int U_FLASH = 0;
struct FakeUpdate {
    int aborts = 0, ends = 0;
    bool begin(uint32_t, int) { return true; }
    size_t write(uint8_t *, size_t size) { return size; }
    void abort() { ++aborts; }
    bool end(bool) { ++ends; return true; }
    bool isFinished() { return true; }
};
extern FakeUpdate Update;
""")
            (path / "esp_rtc_time.h").write_text("""
#pragma once
#include <cstdint>
inline uint64_t esp_rtc_get_time_us() { return 1000; }
""")
            (path / "esp_sleep.h").write_text("""
#pragma once
constexpr int ESP_SLEEP_WAKEUP_TIMER = 1, ESP_SLEEP_WAKEUP_TOUCHPAD = 2;
inline int esp_sleep_get_wakeup_cause() { return 0; }
""")
            (path / "mbedtls" / "sha256.h").write_text("""
#pragma once
#include "Arduino.h"
extern std::atomic<bool> finishing, allow_finish;
struct mbedtls_sha256_context {};
inline void mbedtls_sha256_init(mbedtls_sha256_context *) {}
inline int mbedtls_sha256_starts(mbedtls_sha256_context *, int) { return 0; }
inline int mbedtls_sha256_update(mbedtls_sha256_context *, uint8_t *, size_t)
{ return 0; }
inline int mbedtls_sha256_finish(mbedtls_sha256_context *, uint8_t *digest) {
    finishing = true;
    while (!allow_finish) std::this_thread::yield();
    std::memset(digest, 0, 32);
    return 0;
}
inline void mbedtls_sha256_free(mbedtls_sha256_context *) {}
""")
            (path / "freertos" / "FreeRTOS.h").write_text("""
#pragma once
using BaseType_t = int;
constexpr int portMAX_DELAY = -1, pdPASS = 1;
""")
            (path / "freertos" / "semphr.h").write_text("""
#pragma once
#include <mutex>
using SemaphoreHandle_t = std::mutex *;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::mutex; }
inline int xSemaphoreTake(SemaphoreHandle_t mutex, int)
{ mutex->lock(); return 1; }
inline int xSemaphoreGive(SemaphoreHandle_t mutex) { mutex->unlock(); return 1; }
""")
            (path / "freertos" / "task.h").write_text("""
#pragma once
#include "FreeRTOS.h"
inline int xTaskCreate(void (*)(void *), const char *, int, void *, int, void *)
{ return pdPASS; }
inline void vTaskDelete(void *) {}
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "ota.cpp"
FakeEsp ESP;
FakeUpdate Update;
std::atomic<bool> checked(false), stream_ready(false);
std::atomic<bool> finishing(false), allow_finish(false);
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
bool telegram_send_status(const char *) { return true; }
bool animation_dark_sleep_wakeup() { return false; }

int main()
{
    const char *digest =
        "0000000000000000000000000000000000000000000000000000000000000000";
    bool result = true;
    ota_begin();
    std::thread download([&] { result = ota_install_firmware("https://x", 8, digest); });
    while (!checked) std::this_thread::yield();
    assert(ota_request_demo());
    download.join();
    assert(!result && Update.aborts == 1 && Update.ends == 0 && ESP.restarts == 0);

    ota_demo_finished();
    stream_ready = true;
    std::thread verification([&] {
        result = ota_install_firmware("https://x", 8, digest);
    });
    while (!finishing) std::this_thread::yield();
    assert(ota_request_demo());
    allow_finish = true;
    verification.join();
    assert(!result && Update.aborts == 2 && Update.ends == 0 && ESP.restarts == 0);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-pthread", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "ota_test")],
                check=True,
            )
            subprocess.run([str(path / "ota_test")], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
