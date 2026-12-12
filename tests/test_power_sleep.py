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
bool setCpuFrequencyMhz(uint32_t);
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
enum esp_sleep_wakeup_cause_t { ESP_SLEEP_WAKEUP_TIMER = 4, ESP_SLEEP_WAKEUP_TOUCHPAD = 5 };
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause();
int esp_light_sleep_start();
const char *esp_err_to_name(int);
""")
            (path / "esp_system.h").write_text("""
#pragma once
enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_BROWNOUT };
esp_reset_reason_t esp_reset_reason();
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "firmware.h"
#include "esp_sleep.h"
#include "esp_system.h"

SerialType Serial;
static uint32_t now = 1000;
static bool lit = false, animation = false, pressed = false, portal = false;
static uint8_t brightness = 100;
static bool feedback = false;
static bool ota_ready = true, telegram_ready = true, network = true;
static bool ota_dark_ready = true, net_needed = true;
static bool touch_ready = true, wifi_stop = true;
static uint32_t dark_remaining = 0;
static int dark_saved = 0, ota_saved = 0;
static int sleep_calls = 0, touch_calls = 0, cancelled = 0;
static int light_calls = 0, held = 0, resumed = 0, captured = 0, deferred = 0;
static int frequency = 160;
static esp_reset_reason_t reset_reason = ESP_RST_POWERON;
static int stored_mode = 5, begun = 0;
static bool hold_ok = true;
esp_reset_reason_t esp_reset_reason() { return reset_reason; }
void settings_set_lamp_mode(uint8_t m) { stored_mode = m; }
bool lamp_hold_dark_for_sleep() { return hold_ok; }
bool touch_begin() { begun++; return true; }
static bool frequency_fails = false;
static int light_result = ESP_OK;
static uint64_t timer_interval = 0;
uint32_t millis() { return now; }
t_lamp_mode lamp_get_mode() { if (lit) return lamp_mode_warm; return lamp_mode_off; }
uint8_t lamp_get_brightness() { return brightness; }
bool lamp_prepare_lit_deep_sleep() { held++; return true; }
bool setCpuFrequencyMhz(uint32_t value)
{ if (frequency_fails) return false; frequency = value; return true; }
bool animation_is_active() { return animation; }
bool animation_feedback_is_active() { return feedback; }
bool animation_preview_is_active() { return false; }
uint32_t animation_dark_sleep_remaining_ms() { return dark_remaining; }
void animation_prepare_dark_sleep() { dark_saved++; }
bool ota_dark_sleep_ready() { return ota_dark_ready; }
void ota_prepare_dark_sleep() { ota_saved++; }
bool touch_is_pressed() { return pressed; }
bool wifi_provisioning_is_active() { return portal; }
bool ota_sleep_ready() { return ota_ready; }
bool telegram_network_needed() { return net_needed; }
bool ota_network_needed() { return false; }
bool wifi_is_connected() { return network; }
bool wifi_time_is_synchronized() { return network; }
bool telegram_prepare_sleep(bool require_poll)
{ return telegram_ready && require_poll == (network && dark_remaining == 0); }
void telegram_update(bool ready) { assert(!ready); }
void telegram_cancel_sleep() { cancelled++; }
uint64_t telegram_sleep_interval_us() { return 600000000; }
int esp_sleep_enable_timer_wakeup(uint64_t us)
{ timer_interval = us; return ESP_OK; }
bool touch_prepare_sleep() { touch_calls++; return touch_ready; }
void touch_cancel_sleep() { cancelled++; }
void touch_resume_light_sleep() { resumed++; }
void touch_capture_wake() { assert(resumed == captured + 1); captured++; }
bool wifi_stop_for_sleep() { return wifi_stop; }
void wifi_defer_after_light_sleep() { assert(captured == deferred + 1); deferred++; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
const char *esp_err_to_name(int) { return "error"; }
void esp_deep_sleep_start() { sleep_calls++; }
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return ESP_SLEEP_WAKEUP_TIMER; }
int esp_light_sleep_start() { light_calls++; return light_result; }

int main()
{
    power_handle_brownout();
    assert(sleep_calls == 0 && stored_mode == 5);
    reset_reason = ESP_RST_BROWNOUT;
    hold_ok = false;
    power_handle_brownout();
    assert(sleep_calls == 0 && stored_mode == lamp_mode_off);
    hold_ok = true;
    power_handle_brownout();
    assert(sleep_calls == 1 && touch_calls == 1 && begun == 1);
    assert(timer_interval == 1800000000ULL);
    sleep_calls = 0; touch_calls = 0; timer_interval = 0;
    reset_reason = ESP_RST_POWERON;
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
    net_needed = false; power_update();
    assert(sleep_calls == 1);
    sleep_calls = 0; net_needed = true;
    network = true;
    touch_ready = false; power_update();
    assert(sleep_calls == 0 && cancelled == 1);
    touch_ready = true;
    wifi_stop = false; power_update();
    assert(sleep_calls == 0 && cancelled == 3);
    wifi_stop = true; power_update();
    assert(sleep_calls == 1 && timer_interval == 600000000);
    animation = true;
    lit = true;
    dark_remaining = 120000;
    now = 1000;
    ota_ready = false; // A queued OTA request can be retained during darkness.
    power_update();
    assert(sleep_calls == 2 && timer_interval == 120000000);
    assert(dark_saved == 1 && ota_saved == 1);
    pressed = true;
    power_update();
    assert(sleep_calls == 2);
    pressed = false;
    ota_dark_ready = false; // An active OTA worker must finish first.
    power_update();
    assert(sleep_calls == 2);
    ota_dark_ready = true;
    ota_ready = true;
    dark_remaining = 0;
    animation = false;
    lit = true;
    now += 35000;
    power_update();
    assert(sleep_calls == 3 && held == 1 && frequency == 10);
    assert(power_network_frequency() && frequency == 160);
    brightness = 50;
    now += 35000;
    power_update();
    assert(light_calls == 1 && resumed == 1 && captured == 1 && deferred == 1);
    assert(frequency == 10 && sleep_calls == 3);
    frequency_fails = true;
    assert(!power_network_frequency() && frequency == 10);
    frequency_fails = false;
    assert(power_network_frequency() && frequency == 160);
    light_result = 1;
    now += 35000;
    power_update();
    assert(light_calls == 2 && resumed == 1 && captured == 1 && deferred == 1);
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
