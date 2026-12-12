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
typedef int esp_sleep_source_t;
enum { ESP_OK = 0 };
typedef int esp_err_t;
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause();
esp_err_t esp_sleep_disable_wakeup_source(esp_sleep_source_t);
const char *esp_err_to_name(esp_err_t);
""")
            (path / "esp32-hal-touch-ng.h").write_text("""
#pragma once
#include <cstdint>
uint32_t touchRead(uint8_t);
void touchSleepWakeUpEnable(uint8_t, uint32_t);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <cstdarg>
#include <cstring>
#include "touch.cpp"

static uint32_t now = 0;
static uint32_t value = 1000;
static uint32_t release_at = 0;
static uint32_t delay_extra = 0;
static uint32_t stall_at = 0;
static uint32_t stall_duration = 0;
static uint32_t wake_threshold = 0;
static uint8_t sleep_wake_pin = 0;
static int sleep_wakeup_calls = 0;
static int sleep_disable_calls = 0;
static int sleep_config_logs = 0;
static unsigned long sleep_config_threshold = 0;
static int touch_activation_logs = 0;
static bool read_fails = false;
static int debug_logs = 0;
static unsigned long debug_raw = 0, debug_baseline = 0, debug_threshold = 0;
static unsigned int debug_active = 0;
static esp_sleep_wakeup_cause_t cause = ESP_SLEEP_WAKEUP_UNDEFINED;
static uint32_t stored_baseline = 0;
static uint32_t sensitivity = 100;
static uint32_t long_duration = 900;
static bool save_baseline_ok = true;
static bool dark_wakeup = false;
static bool lit_wakeup = false;
bool animation_dark_sleep_wakeup() { return dark_wakeup; }
bool lamp_lit_deep_sleep_wakeup() { return lit_wakeup; }
bool settings_touch_baseline(uint32_t *out)
{ if (!stored_baseline) return false; *out = stored_baseline; return true; }
bool settings_set_touch_baseline(uint32_t baseline)
{ if (!save_baseline_ok) return false; stored_baseline = baseline; return true; }
uint32_t settings_touch_sensitivity() { return sensitivity; }
uint32_t settings_long_touch_duration() { return long_duration; }
uint32_t millis() { return now; }
void delay(uint32_t ms)
{
    now += ms + delay_extra;
    delay_extra = 0;
    if (stall_at && now >= stall_at) {
        now += stall_duration;
        stall_at = 0;
    }
    if (release_at && now >= release_at) {
        value = 1000;
        release_at = 0;
    }
}
int digitalPinToTouchChannel(uint8_t) { return 5; }
uint32_t touchRead(uint8_t pin)
{
    assert(pin == D4);
    if (read_fails) return 0;
    return value;
}
void touchSleepWakeUpEnable(uint8_t pin, uint32_t threshold)
{
    sleep_wake_pin = pin;
    wake_threshold = threshold;
    sleep_wakeup_calls++;
}
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return cause; }
int esp_sleep_enable_touchpad_wakeup() { return ESP_OK; }
int esp_sleep_disable_wakeup_source(esp_sleep_source_t)
{ sleep_disable_calls++; return ESP_OK; }
const char *esp_err_to_name(int) { return "error"; }
void diagnostics_log(t_diagnostic_level, const char *, const char *format, ...)
{
    if (std::strncmp(format, "Touch activation:", 17) == 0) {
        touch_activation_logs++;
        return;
    }
    if (std::strncmp(format, "Requested touch sleep wake", 26) == 0) {
        va_list args;
        va_start(args, format);
        sleep_config_threshold = va_arg(args, unsigned long);
        va_end(args);
        sleep_config_logs++;
        return;
    }
    if (std::strncmp(format, "Reading:", 8) != 0) return;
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
    g_touch_active_observed = false;
    g_touch_wake_event = touch_event_none;
    release_at = 0;
    delay_extra = 0;
    stall_at = 0;
    stall_duration = 0;
    now = 400;
    cause = ESP_SLEEP_WAKEUP_TOUCHPAD;
}

int main()
{
    int previous_wakeups;
    int previous_disables;

    read_fails = true;
    assert(!touch_begin());
    read_fails = false;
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
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_poll_interval_ms;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_long);
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::long_touch_duration_ms;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::provisioning_touch_duration_ms -
        lamp_config::long_touch_duration_ms - 1;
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
    assert(sleep_wakeup_calls == 1 && sleep_wake_pin == D4);
    assert(sleep_config_logs == 1 && sleep_config_threshold == 60);
    previous_wakeups = sleep_wakeup_calls;
    value = 1100;
    assert(!touch_prepare_sleep());
    assert(sleep_wakeup_calls == previous_wakeups);
    value = 1000;
    previous_disables = sleep_disable_calls;
    touch_cancel_sleep();
    assert(sleep_disable_calls == previous_disables + 1);
    reboot();
    // A hardware touch wake with a still-settling sensor is a short touch.
    dark_wakeup = true;
    value = 1000;
    now = 1500;
    assert(touch_begin());
    assert(touch_is_pressed());
    now += 60;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms + 60;
    assert(touch_poll() == touch_event_short);
    dark_wakeup = false;
    lit_wakeup = true;
    reboot();
    value = 1000;
    assert(touch_begin());
    assert(touch_is_pressed());
    now += lamp_config::touch_release_debounce_ms + 120;
    touch_poll();
    now += lamp_config::touch_release_debounce_ms + 120;
    assert(touch_poll() == touch_event_short);
    lit_wakeup = false;
    // Ordinary idle deep sleep also honors a released touch wake.
    reboot();
    value = 1000;
    assert(touch_begin());
    touch_capture_wake();
    assert(touch_poll() == touch_event_short);
    now += 60;
    cause = ESP_SLEEP_WAKEUP_TIMER;
    touch_resume_light_sleep();
    assert(!touch_is_pressed());
    cause = ESP_SLEEP_WAKEUP_TOUCHPAD;
    touch_resume_light_sleep();
    assert(touch_is_pressed());
    touch_capture_wake();
    assert(touch_poll() == touch_event_short);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_none);
    value = 1100;
    touch_resume_light_sleep();
    assert(touch_is_pressed());
    value = 1000;
    now += 15;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_short);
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
    now = g_touch_pressed_at + lamp_config::long_touch_duration_ms;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_poll_interval_ms;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += 60;
    assert(touch_poll() == touch_event_long);
    assert(touch_activation_logs > 0);
    now += 15;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += 75;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += 60;
    assert(touch_poll() == touch_event_short);
    value = 1100;
    assert(!touch_prepare_sleep());
    reboot();
    value = 1100;
    assert(touch_begin());
    now = g_touch_pressed_at + 4999;
    assert(touch_poll() == touch_event_none);
    now += 15;
    assert(touch_poll() == touch_event_provisioning);
    now += 16;
    assert(touch_poll() == touch_event_none);
    now += 16;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    reboot();
    value = 1100;
    assert(touch_begin());
    now = g_touch_pressed_at + 5000;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += 60;
    assert(touch_poll() == touch_event_short);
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
    previous_wakeups = sleep_wakeup_calls;
    assert(touch_prepare_sleep() && wake_threshold == 40);
    assert(sleep_wakeup_calls == previous_wakeups + 1 &&
        sleep_config_threshold == 40);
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
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_poll_interval_ms;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_long);

    // A delayed awake poll must not turn a short touch into a long touch.
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += 100;
    assert(touch_poll() == touch_event_none);
    now += 1500;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_short);

    // A release between samples at the threshold is not a verified long hold.
    now += 60;
    value = 1100;
    assert(touch_poll() == touch_event_none);
    now += long_duration - lamp_config::touch_poll_interval_ms;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_poll_interval_ms;
    value = 1000;
    assert(touch_poll() == touch_event_none);
    now += lamp_config::touch_release_debounce_ms;
    assert(touch_poll() == touch_event_short);

    // Capture a deep-sleep wake before delayed startup work.
    reboot();
    lit_wakeup = true;
    sensitivity = 100;
    long_duration = 900;
    value = 1100;
    now = 1500;
    assert(touch_begin());
    release_at = now + 150;
    touch_capture_wake();
    now += 1500;
    assert(touch_poll() == touch_event_short);

    // Capture a light-sleep wake before a delayed network restart.
    reboot();
    lit_wakeup = false;
    value = 1000;
    assert(touch_begin());
    value = 1100;
    touch_resume_light_sleep();
    release_at = now + 150;
    touch_capture_wake();
    now += 1500;
    assert(touch_poll() == touch_event_short);

    // A genuinely held wake still produces a long touch.
    value = 1100;
    touch_resume_light_sleep();
    release_at = now + 1100;
    touch_capture_wake();
    assert(touch_poll() == touch_event_long);

    // A scheduling gap must not turn a short wake into a long touch.
    value = 1100;
    touch_resume_light_sleep();
    release_at = now + 100;
    delay_extra = 1000;
    touch_capture_wake();
    assert(touch_poll() == touch_event_short);

    // An observed long hold remains long if a later gap crosses five seconds.
    value = 1100;
    touch_resume_light_sleep();
    stall_at = now + 1200;
    stall_duration = 5000;
    release_at = stall_at + 100;
    touch_capture_wake();
    assert(touch_poll() == touch_event_long);

    // A five-second wake hold still starts provisioning once.
    value = 1100;
    touch_resume_light_sleep();
    touch_capture_wake();
    assert(touch_poll() == touch_event_provisioning);
    assert(touch_is_pressed());
    value = 1000;
    now += 15;
    assert(touch_poll() == touch_event_none);
    now += 60;
    assert(touch_poll() == touch_event_none);

    // A sensor read failure must not trap startup in wake capture.
    value = 1100;
    touch_resume_light_sleep();
    read_fails = true;
    touch_capture_wake();
    assert(!touch_is_pressed());
    read_fails = false;
    assert(touch_poll() == touch_event_none);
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
