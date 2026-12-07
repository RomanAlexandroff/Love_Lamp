import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class TouchWakeTests(unittest.TestCase):
    def test_wake_gestures_and_threshold(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
            (path / "driver").mkdir()
            for name in ("touch.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
#include <algorithm>
using std::max;
class String {};
#define RTC_DATA_ATTR
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
uint32_t millis();
void delay(uint32_t);
uint32_t touchRead(uint8_t);
int digitalPinToTouchChannel(uint8_t);
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_5 = 5 };
""")
            (path / "esp_sleep.h").write_text("""
#pragma once
enum esp_sleep_wakeup_cause_t {
    ESP_SLEEP_WAKEUP_UNDEFINED,
    ESP_SLEEP_WAKEUP_TIMER,
    ESP_SLEEP_WAKEUP_TOUCHPAD
};
enum { ESP_OK = 0 };
typedef int esp_err_t;
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause();
esp_err_t esp_sleep_enable_touchpad_wakeup();
const char *esp_err_to_name(esp_err_t);
""")
            (path / "driver" / "touch_sensor.h").write_text("""
#pragma once
#include <cstdint>
#include "esp_sleep.h"
enum touch_pad_t { TOUCH_PAD_MAX = 15 };
esp_err_t touch_pad_sleep_channel_enable(touch_pad_t, bool);
esp_err_t touch_pad_sleep_set_threshold(touch_pad_t, uint32_t);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "touch.cpp"

static uint32_t now = 0;
static uint32_t value = 1000;
static uint32_t wake_threshold = 0;
static esp_sleep_wakeup_cause_t cause = ESP_SLEEP_WAKEUP_UNDEFINED;
uint32_t millis() { return now; }
void delay(uint32_t ms) { now += ms; }
uint32_t touchRead(uint8_t) { return value; }
int digitalPinToTouchChannel(uint8_t) { return 5; }
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return cause; }
int esp_sleep_enable_touchpad_wakeup() { return ESP_OK; }
int touch_pad_sleep_channel_enable(touch_pad_t, bool) { return ESP_OK; }
int touch_pad_sleep_set_threshold(touch_pad_t, uint32_t threshold)
{ wake_threshold = threshold; return ESP_OK; }
const char *esp_err_to_name(int) { return "error"; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}

void reboot()
{
    g_touch_baseline = 0;
    g_touch_pressed_at = 0;
    g_touch_last_poll_at = 0;
    g_touch_released_at = 0;
    g_touch_pressed = false;
    g_touch_initialized = false;
    now = 400;
    cause = ESP_SLEEP_WAKEUP_TOUCHPAD;
}

int main()
{
    assert(touch_begin());
    assert(touch_prepare_sleep());
    assert(wake_threshold == 60);
    reboot();
    value = 1100;
    assert(touch_begin());
    assert(touch_poll() == touch_event_none);
    now = 1499;
    value = 1000;
    assert(touch_poll() == touch_event_short);
    reboot();
    value = 1100;
    assert(touch_begin());
    assert(touch_poll() == touch_event_none);
    now = 1500;
    value = 1000;
    assert(touch_poll() == touch_event_long);
    value = 1100;
    assert(!touch_prepare_sleep());
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "touch_test")],
                check=True,
            )
            subprocess.run([str(path / "touch_test")], check=True)


if __name__ == "__main__":
    unittest.main()
