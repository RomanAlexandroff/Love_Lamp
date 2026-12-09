import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class PowerSleepTests(unittest.TestCase):
    def test_sleep_gates_and_wake_configuration(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
            for name in ("power.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
class String {};
struct SerialType { void flush() {} };
extern SerialType Serial;
uint32_t millis();
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_0 = 0, ADC_CHANNEL_5 = 5 };
""")
            (path / "esp_sleep.h").write_text("""
#pragma once
#include <cstdint>
typedef int esp_err_t;
constexpr int ESP_OK = 0;
int esp_sleep_enable_timer_wakeup(uint64_t);
void esp_deep_sleep_start();
const char *esp_err_to_name(int);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "firmware.h"
#include "esp_sleep.h"

SerialType Serial;
static uint32_t now = 1000;
static bool lit = false, animation = false, pressed = false, portal = false;
static bool feedback = false;
static bool ota_ready = true, telegram_ready = true, network = true;
static bool touch_ready = true, wifi_stop = true;
static int sleep_calls = 0, touch_calls = 0, cancelled = 0;
static uint64_t timer_interval = 0;
uint32_t millis() { return now; }
t_lamp_mode lamp_get_mode() { if (lit) return lamp_mode_warm; return lamp_mode_off; }
bool animation_is_active() { return animation; }
bool animation_feedback_is_active() { return feedback; }
bool touch_is_pressed() { return pressed; }
bool wifi_provisioning_is_active() { return portal; }
bool ota_sleep_ready() { return ota_ready; }
bool wifi_is_connected() { return network; }
bool wifi_time_is_synchronized() { return network; }
bool telegram_prepare_sleep(bool require_poll)
{ return telegram_ready && require_poll == network; }
void telegram_cancel_sleep() { cancelled++; }
uint64_t telegram_sleep_interval_us() { return 600000000; }
int esp_sleep_enable_timer_wakeup(uint64_t us)
{ timer_interval = us; return ESP_OK; }
bool touch_prepare_sleep() { touch_calls++; return touch_ready; }
void touch_cancel_sleep() { cancelled++; }
bool wifi_stop_for_sleep() { return wifi_stop; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
const char *esp_err_to_name(int) { return "error"; }
void esp_deep_sleep_start() { sleep_calls++; }

int main()
{
    lit = true; power_update(); lit = false;
    animation = true; power_update(); animation = false;
    feedback = true; power_update(); feedback = false;
    pressed = true; power_update(); pressed = false;
    portal = true; power_update(); portal = false;
    ota_ready = false; power_update(); ota_ready = true;
    telegram_ready = false; power_update(); telegram_ready = true;
    assert(sleep_calls == 0 && touch_calls == 0);
    now += 35000;
    network = false; power_update();
    assert(sleep_calls == 0);
    network = true;
    touch_ready = false; power_update();
    assert(sleep_calls == 0 && cancelled == 1);
    touch_ready = true;
    wifi_stop = false; power_update();
    assert(sleep_calls == 0 && cancelled == 3);
    wifi_stop = true; power_update();
    assert(sleep_calls == 1 && timer_interval == 600000000);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "power.cpp"), str(path / "test.cpp"),
                 "-o", str(path / "power_test")],
                check=True,
            )
            subprocess.run([str(path / "power_test")], check=True)


if __name__ == "__main__":
    unittest.main()
