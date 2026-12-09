import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class LightAnimationTests(unittest.TestCase):
    def test_provisioning_gesture_preserves_lamp_and_message_state(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            for name in ("application.cpp", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
class String {};
void delay(uint32_t);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "application.cpp"

static t_lamp_mode mode = lamp_mode_off;
static bool cycle = false;
static bool start_ok = true;
static bool reply_ok = true;
static int starts = 0, flashes = 0, replies = 0, cancellations = 0, acks = 0;
static int touch_flashes = 0;
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
bool wifi_start_provisioning() { starts++; return start_ok; }
void animation_start_provisioning_feedback() { flashes++; }
bool animation_is_active() { return cycle; }
void animation_cancel() { cancellations++; cycle = false; }
bool telegram_send_affectionate_message()
{ assert(touch_flashes == replies + 1); replies++; return reply_ok; }
bool telegram_send_animation_acknowledgement() { acks++; return true; }
void animation_start_touch_feedback() { touch_flashes++; }
t_lamp_mode lamp_get_mode() { return mode; }
void lamp_set_mode(t_lamp_mode value) { mode = value; }
void settings_set_lamp_mode(uint8_t) {}
bool lamp_begin() { return true; }
void battery_begin() {}
void animation_begin() {}
uint8_t settings_lamp_mode() { return 0; }
bool touch_begin() { return true; }
bool wifi_begin() { return true; }
bool telegram_begin() { return true; }
void ota_begin() {}
bool animation_get_levels(uint8_t *, uint8_t *) { return false; }
void lamp_set_animation_levels(uint8_t, uint8_t) {}
void battery_update() {}
void wifi_update() {}
t_touch_event touch_poll() { return touch_event_none; }
bool wifi_is_connected() { return false; }
bool wifi_time_is_synchronized() { return false; }
void telegram_update(bool) {}
bool telegram_take_incoming_message() { return false; }
bool telegram_take_ota_request() { return false; }
void ota_request() {}
void animation_start() {}
void animation_update() {}
bool animation_feedback_is_active() { return false; }
bool animation_preview_is_active() { return false; }
void ota_update(bool, bool) {}
void power_update() {}
void delay(uint32_t) {}

int main()
{
    for (int i = lamp_mode_off; i <= lamp_mode_mixed; ++i) {
        mode = static_cast<t_lamp_mode>(i);
        application_handle_touch(touch_event_provisioning);
        assert(mode == i);
    }
    cycle = true;
    application_handle_touch(touch_event_provisioning);
    assert(cycle && cancellations == 0 && replies == 0);
    assert(starts == 5 && flashes == 5);
    start_ok = false;
    application_handle_touch(touch_event_provisioning);
    assert(flashes == 5 && cycle);
    application_handle_touch(touch_event_long);
    assert(!cycle && cancellations == 1 && replies == 1 && acks == 0);
    assert(touch_flashes == 1);
    reply_ok = false;
    application_handle_touch(touch_event_long);
    assert(replies == 2 && touch_flashes == 2);
    application_handle_touch(touch_event_short);
    assert(acks == 0);
    cycle = true;
    application_handle_touch(touch_event_short);
    assert(!cycle && cancellations == 2 && replies == 2 && acks == 1);
    assert(touch_flashes == 2);
    application_handle_touch(touch_event_short);
    assert(acks == 1);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "application_test")],
                check=True,
            )
            subprocess.run([str(path / "application_test")], check=True)

    def test_animation_timing_and_lamp_mode_restoration(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
            for name in ("animation.cpp", "lamp.cpp", "config.h", "firmware.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
class String {};
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
uint32_t millis();
uint32_t esp_random();
bool ledcAttach(uint8_t, uint32_t, uint8_t);
bool ledcWrite(uint8_t, uint32_t);
bool ledcDetach(uint8_t);
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_0 = 0, ADC_CHANNEL_5 = 5 };
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <ctime>
time_t fake_time(time_t *);
#define time fake_time
#include "animation.cpp"
#undef time
#include "lamp.cpp"

static uint32_t now = 0;
static time_t clock_now = 1700000000;
static bool stored_active = false;
static uint64_t stored_start = 0;
static uint32_t random_index = 0;
static uint8_t output[10] = {};
static uint8_t brightness = 100;
static bool brightness_save_ok = true;
static uint8_t saved_animation = 0;
static bool animation_save_ok = true;
uint32_t millis() { return now; }
time_t fake_time(time_t *) { return clock_now; }
uint32_t esp_random()
{
    const uint32_t values[] = {191, 255, 0, 191, 0, 0};
    return values[(random_index++) % 6];
}
bool ledcAttach(uint8_t, uint32_t, uint8_t) { return true; }
bool ledcWrite(uint8_t pin, uint32_t level)
{ output[pin] = level; return true; }
bool ledcDetach(uint8_t) { return true; }
bool settings_communication_active() { return stored_active; }
uint64_t settings_communication_started_at_epoch() { return stored_start; }
void settings_set_communication_cycle(bool active, uint64_t start)
{ stored_active = active; stored_start = start; }
uint8_t settings_animation() { return saved_animation; }
bool settings_set_animation(uint8_t value)
{ if (!animation_save_ok || value >= lamp_config::animation_count) return false;
  saved_animation = value; return true; }
uint8_t settings_brightness() { return brightness; }
bool settings_set_brightness(uint8_t value)
{ if (!brightness_save_ok || value > 100) return false;
  brightness = value; return true; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}

int main()
{
    uint8_t warm, cold;
    assert(lamp_begin());
    lamp_set_mode(lamp_mode_warm);
    assert(output[D1] == 255 && output[D0] == 0);
    assert(lamp_get_brightness() == 100);
    assert(lamp_set_brightness(50));
    lamp_set_mode(lamp_mode_warm);
    assert(output[D1] == 128 && output[D0] == 0);
    lamp_set_mode(lamp_mode_cold);
    assert(output[D1] == 0 && output[D0] == 128);
    lamp_set_mode(lamp_mode_mixed);
    assert(output[D1] == 128 && output[D0] == 128);
    assert(lamp_begin() && lamp_get_brightness() == 50);
    lamp_set_mode(lamp_mode_mixed);
    assert(output[D1] == 128 && output[D0] == 128);
    lamp_set_animation_levels(200, 80);
    assert(output[D1] == 100 && output[D0] == 40);
    animation_start_touch_feedback();
    now = 500;
    assert(animation_get_levels(&warm, &cold));
    lamp_set_animation_levels(warm, cold);
    assert(output[D1] == 128 && output[D0] == 0);
    assert(lamp_set_brightness(0));
    lamp_set_animation_levels(warm, cold);
    assert(output[D1] == 0 && output[D0] == 0);
    lamp_set_mode(lamp_mode_mixed);
    assert(output[D1] == 0 && output[D0] == 0);
    brightness_save_ok = false;
    assert(!lamp_set_brightness(100) && lamp_get_brightness() == 0);
    brightness_save_ok = true;
    assert(lamp_set_brightness(100));
    lamp_set_mode(lamp_mode_warm);
    now = 0;
    animation_begin();
    animation_start();
    g_animation.epoch_timing = false;
    assert(animation_get_levels(&warm, &cold));
    assert(warm == 0 && cold == 0);
    now = 120;
    animation_update();
    assert(animation_get_levels(&warm, &cold));
    assert(warm + cold >= 254);
    assert(lamp_set_brightness(50));
    lamp_set_animation_levels(warm, cold);
    assert(output[D1] == (warm * 50 + 50) / 100);
    assert(output[D0] == (cold * 50 + 50) / 100);
    assert(lamp_set_brightness(100));
    now = 280;
    animation_get_levels(&warm, &cold);
    assert(warm + cold <= 40);
    now = 400;
    animation_get_levels(&warm, &cold);
    assert(warm + cold >= 219 && warm + cold <= 220);
    now = 650;
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0);
    now = 1320;
    animation_get_levels(&warm, &cold);
    assert(warm + cold >= 254);
    now = 2400;
    animation_get_levels(&warm, &cold);
    now = 3400;
    animation_get_levels(&warm, &cold);
    assert(g_color_warm > 0 && g_color_warm < 191);
    lamp_set_animation_levels(warm, cold);
    assert(lamp_get_mode() == lamp_mode_warm);
    now = 179999;
    animation_update();
    assert(animation_is_illuminated());
    now = 180000;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(!animation_is_illuminated());
    assert(warm == 0 && cold == 0);
    now = 299999;
    animation_update();
    assert(!animation_is_illuminated());
    now = 300000;
    animation_update();
    assert(animation_is_illuminated());
    now = 359999;
    animation_update();
    assert(animation_is_illuminated());
    now = 360000;
    animation_update();
    assert(!animation_is_illuminated());
    now = 480000;
    animation_update();
    assert(animation_is_illuminated());
    animation_start_touch_feedback();
    now += 250;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(warm == 127 && cold == 0);
    now += 250;
    animation_get_levels(&warm, &cold);
    assert(warm == 255 && cold == 0);
    now += 500;
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0);
    now += 500;
    animation_get_levels(&warm, &cold);
    assert(warm == 255 && cold == 0);
    now += 500;
    animation_update();
    assert(!animation_feedback_is_active());
    animation_start_provisioning_feedback();
    for (int i = 0; i < 4; ++i) {
        animation_get_levels(&warm, &cold);
        assert(warm == 0 && cold == (i % 2 == 0 ? 255 : 0));
        now += 100;
        animation_update();
    }
    assert(!animation_feedback_is_active());
    assert(animation_is_active());

    // Preview does not cancel or persist the real communication cycle.
    assert(animation_count() == 13);
    for (uint8_t i = 0; i < animation_count(); ++i)
        assert(animation_name(i) != nullptr);
    assert(animation_name(13) == nullptr);
    assert(!animation_preview_start(13));
    assert(animation_preview_start(1));
    now += 3600000;
    assert(animation_get_levels(&warm, &cold));
    assert(animation_preview_is_active() && stored_active && saved_animation == 0);
    assert(animation_preview_start(2) && g_preview_animation == 2);
    animation_preview_stop();
    assert(!g_preview_active && animation_is_active() && stored_active);
    assert(animation_preview_start(1));
    animation_save_ok = false;
    assert(!animation_select(1));
    assert(!g_preview_active && saved_animation == 0);
    animation_save_ok = true;
    assert(animation_select(1) && saved_animation == 1);
    animation_begin();
    assert(g_selected_animation == 1);
    animation_get_levels(&warm, &cold);
    assert(warm == 15 && cold == 5);
    now += 1600;
    animation_get_levels(&warm, &cold);
    assert(warm == 45 && cold == 10);
    saved_animation = 0;
    for (uint8_t i = 1; i < animation_count(); ++i) {
        uint8_t first_warm, first_cold;
        uint8_t later_warm, later_cold;
        now = 0;
        assert(animation_preview_start(i));
        animation_get_levels(&first_warm, &first_cold);
        now = g_patterns[i].duration_ms * 2 / 5;
        animation_get_levels(&later_warm, &later_cold);
        assert(first_warm != later_warm || first_cold != later_cold);
        now = g_patterns[i].duration_ms;
        animation_get_levels(&warm, &cold);
        assert(warm == first_warm && cold == first_cold);
    }
    animation_preview_stop();

    // Fireworks include quick bursts, fading sparks and a dark pause.
    now = 0;
    assert(animation_preview_start(12));
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0 && saved_animation == 0);
    now = 180;
    animation_get_levels(&warm, &cold);
    assert(warm == 255 && cold == 175);
    now = 600;
    animation_get_levels(&warm, &cold);
    assert(warm == 10 && cold == 10);
    now = 840;
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0);
    now = 1060;
    animation_get_levels(&warm, &cold);
    assert(warm == 110 && cold == 255);
    now = 5000;
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0);
    assert(animation_select(12) && saved_animation == 12);
    animation_begin();
    assert(g_selected_animation == 12);

    // The song has varied phrases over three minutes and loops seamlessly.
    now = 0;
    assert(animation_preview_start(11));
    animation_get_levels(&warm, &cold);
    assert(warm == 35 && cold == 35);
    now = 7500;
    animation_get_levels(&warm, &cold);
    assert(warm != 35 || cold != 35);
    now = 179999;
    animation_get_levels(&warm, &cold);
    assert(warm >= 34 && warm <= 36 && cold >= 34 && cold <= 36);
    now = 180000;
    animation_get_levels(&warm, &cold);
    assert(warm == 35 && cold == 35);
    animation_preview_stop();
    now = 1000;
    assert(animation_select(11));
    animation_start();
    g_animation.epoch_timing = false;
    now = 8500;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(warm != 35 || cold != 35);
    now = 181000;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(!animation_is_illuminated() && warm == 0 && cold == 0);
    now = 301000;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(animation_is_illuminated() && (warm != 0 || cold != 0));

    // Restore from the saved synchronized start time, not a repeating offset.
    clock_now = stored_start + 179;
    animation_begin();
    animation_update();
    assert(animation_is_illuminated());
    clock_now = stored_start + 181;
    animation_update();
    assert(!animation_is_illuminated());
    clock_now = stored_start + 301;
    animation_update();
    assert(animation_is_illuminated());
    clock_now = stored_start + 361;
    animation_update();
    assert(!animation_is_illuminated());

    g_animation.epoch_timing = false;
    g_animation.restoring = false;
    g_animation.cycle_started_at = 0;
    now = 12UL * 60UL * 60UL * 1000UL;
    animation_update();
    assert(!animation_is_active());
    assert(!animation_get_levels(&warm, &cold));
    lamp_set_mode(lamp_get_mode());
    assert(output[D1] == 255 && output[D0] == 0);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "test.cpp"), "-o", str(path / "light_test")],
                check=True,
            )
            subprocess.run([str(path / "light_test")], check=True)


if __name__ == "__main__":
    unittest.main()
