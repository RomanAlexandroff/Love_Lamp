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
int digitalPinToTouchChannel(uint8_t);
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_0 = 0, ADC_CHANNEL_5 = 5 };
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
enum touch_fsm_mode_t { TOUCH_FSM_MODE_TIMER };
esp_err_t touch_pad_init();
esp_err_t touch_pad_deinit();
esp_err_t touch_pad_config(touch_pad_t);
esp_err_t touch_pad_set_fsm_mode(touch_fsm_mode_t);
esp_err_t touch_pad_fsm_start();
esp_err_t touch_pad_read_raw_data(touch_pad_t, uint32_t *);
esp_err_t touch_pad_sleep_channel_enable(touch_pad_t, bool);
esp_err_t touch_pad_sleep_set_threshold(touch_pad_t, uint32_t);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <cstdarg>
#include <cstring>
#include "touch.cpp"

static uint32_t now = 0;
static uint32_t value = 1000;
static uint32_t wake_threshold = 0;
static bool read_fails = false;
static bool init_fails = false;
static int debug_logs = 0;
static unsigned long debug_raw = 0, debug_baseline = 0, debug_threshold = 0;
static unsigned int debug_active = 0;
static esp_sleep_wakeup_cause_t cause = ESP_SLEEP_WAKEUP_UNDEFINED;
static uint32_t stored_baseline = 0;
static uint32_t sensitivity = 100;
static uint32_t long_duration = 900;
static bool save_baseline_ok = true;
bool settings_touch_baseline(uint32_t *out)
{ if (!stored_baseline) return false; *out = stored_baseline; return true; }
bool settings_set_touch_baseline(uint32_t baseline)
{ if (!save_baseline_ok) return false; stored_baseline = baseline; return true; }
uint32_t settings_touch_sensitivity() { return sensitivity; }
uint32_t settings_long_touch_duration() { return long_duration; }
uint32_t millis() { return now; }
void delay(uint32_t ms) { now += ms; }
int digitalPinToTouchChannel(uint8_t) { return 5; }
int touch_pad_init() { return init_fails ? 1 : ESP_OK; }
int touch_pad_deinit() { return ESP_OK; }
int touch_pad_config(touch_pad_t) { return ESP_OK; }
int touch_pad_set_fsm_mode(touch_fsm_mode_t) { return ESP_OK; }
int touch_pad_fsm_start() { return ESP_OK; }
int touch_pad_read_raw_data(touch_pad_t, uint32_t *reading)
{
    if (read_fails) return 1;
    *reading = value;
    return ESP_OK;
}
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return cause; }
int esp_sleep_enable_touchpad_wakeup() { return ESP_OK; }
int touch_pad_sleep_channel_enable(touch_pad_t, bool) { return ESP_OK; }
int touch_pad_sleep_set_threshold(touch_pad_t, uint32_t threshold)
{ wake_threshold = threshold; return ESP_OK; }
const char *esp_err_to_name(int) { return "error"; }
void diagnostics_log(t_diagnostic_level, const char *, const char *format, ...)
{
    if (std::strncmp(format, "Raw:", 4) != 0) return;
    va_list args;
    va_start(args, format);
    debug_raw = va_arg(args, unsigned long);
    debug_baseline = va_arg(args, unsigned long);
    debug_threshold = va_arg(args, unsigned long);
    debug_active = va_arg(args, unsigned int);
    va_end(args);
    debug_logs++;
}

void reboot()
{
    g_touch_baseline = 0;
    g_touch_pressed_at = 0;
    g_touch_last_poll_at = 0;
    g_touch_released_at = 0;
    g_touch_pressed = false;
    g_touch_provisioning_reported = false;
    g_touch_initialized = false;
    now = 400;
    cause = ESP_SLEEP_WAKEUP_TOUCHPAD;
}

int main()
{
    init_fails = true;
    assert(!touch_begin());
    init_fails = false;
    save_baseline_ok = false;
    assert(!touch_begin());
    save_baseline_ok = true;
    assert(touch_begin());
    assert(stored_baseline == 1000 && touch_threshold() == 60);
    assert(!touch_set_sensitivity(49) && !touch_set_sensitivity(151));
    assert(touch_set_sensitivity(150) && touch_threshold() == 40);
    assert(touch_set_sensitivity(50) && touch_threshold() == 120);
    assert(touch_set_sensitivity(100));
    value = 980;
    now += 60;
    assert(touch_poll() == touch_event_none);
    assert(g_touch_baseline == 1000);
    now += 250;
    value = 1100;
    assert(touch_poll() == touch_event_none);

    // A brief sensor dropout during one physical touch must not end it.
    value = 1000;
    now += 15;
    assert(touch_poll() == touch_event_none);
    assert(touch_is_pressed());
    now += 15;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    assert(touch_is_pressed() && !g_touch_release_pending);
    value = 1000;
    now += 15;
    assert(touch_poll() == touch_event_none);
    assert(touch_is_pressed() && !touch_prepare_sleep());
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_short);
    assert(!touch_is_pressed());
    now += 60;
    assert(touch_poll() == touch_event_none);

    // Long-touch duration ends at the first release sample.
    value = 1100;
    now += 60;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::long_touch_duration_ms;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_long);
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::provisioning_touch_duration_ms - 1;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_long);
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::provisioning_touch_duration_ms;
    assert(touch_poll() == touch_event_provisioning);
    now += 15;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_none);
    read_fails = true;
    assert(!touch_prepare_sleep());
    assert(touch_poll() == touch_event_none);
    read_fails = false;
    assert(touch_prepare_sleep());
    assert(wake_threshold == 60);
    reboot();
    value = 1100;
    assert(touch_begin());
    assert(g_touch_baseline == 1000);
    assert(touch_poll() == touch_event_none);
    now = 899;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now = 959;
    assert(touch_poll() == touch_event_short);
    reboot();
    value = 1100;
    assert(touch_begin());
    assert(touch_poll() == touch_event_none);
    now = 900;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now = 960;
    assert(touch_poll() == touch_event_long);
    now = 975;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now = 1050;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now = 1110;
    assert(touch_poll() == touch_event_short);
    value = 1100;
    assert(!touch_prepare_sleep());
    reboot();
    value = 1100;
    assert(touch_begin());
    now = 4999;
    assert(touch_poll() == touch_event_none);
    now = 5014;
    assert(touch_poll() == touch_event_provisioning);
    now = 5030;
    assert(touch_poll() == touch_event_none);
    now = 5046;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    reboot();
    value = 1100;
    assert(touch_begin());
    now = 5000;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now = 5060;
    assert(touch_poll() == touch_event_provisioning);
    cause = ESP_SLEEP_WAKEUP_UNDEFINED;
    sensitivity = 150;
    long_duration = 1200;
    value = 1400;
    g_touch_initialized = false;
    g_touch_pressed = false;
    assert(touch_begin());
    assert(g_touch_baseline == 1000 && touch_threshold() == 40);
    assert(!touch_prepare_sleep());
    value = 1000;
    assert(touch_prepare_sleep() && wake_threshold == 40);
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += 1000;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_short);
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += 1200;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_long);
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
