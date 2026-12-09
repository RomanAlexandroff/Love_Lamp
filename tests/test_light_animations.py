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
static int starts = 0, flashes = 0, replies = 0, cancellations = 0, acks = 0;
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}
bool wifi_start_provisioning() { starts++; return start_ok; }
void animation_start_provisioning_feedback() { flashes++; }
bool animation_is_active() { return cycle; }
void animation_cancel() { cancellations++; cycle = false; }
bool telegram_send_affectionate_message() { replies++; return true; }
bool telegram_send_animation_acknowledgement() { acks++; return true; }
void animation_start_feedback(t_reply_result) {}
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
bool telegram_take_reply_result(t_reply_result *) { return false; }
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
    application_handle_touch(touch_event_short);
    assert(acks == 0);
    cycle = true;
    application_handle_touch(touch_event_short);
    assert(!cycle && cancellations == 2 && replies == 1 && acks == 1);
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
enum adc_channel_t { ADC_CHANNEL_5 = 5 };
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "animation.cpp"
#include "lamp.cpp"

static uint32_t now = 0;
static uint32_t random_index = 0;
static uint8_t output[10] = {};
uint32_t millis() { return now; }
uint32_t esp_random()
{
    const uint32_t values[] = {191, 255, 0, 191, 0, 0};
    return values[(random_index++) % 6];
}
bool ledcAttach(uint8_t, uint32_t, uint8_t) { return true; }
bool ledcWrite(uint8_t pin, uint32_t level)
{ output[pin] = level; return true; }
bool ledcDetach(uint8_t) { return true; }
bool settings_communication_active() { return false; }
uint64_t settings_communication_started_at_epoch() { return 0; }
void settings_set_communication_cycle(bool, uint64_t) {}
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}

int main()
{
    uint8_t warm, cold;
    assert(lamp_begin());
    lamp_set_mode(lamp_mode_warm);
    assert(output[D1] == 255 && output[D0] == 0);
    animation_begin();
    animation_start();
    g_animation.epoch_timing = false;
    assert(animation_get_levels(&warm, &cold));
    assert(warm == 0 && cold == 0);
    now = 1000;
    animation_update();
    assert(animation_get_levels(&warm, &cold));
    assert(warm == 127 && cold == 0);
    now = 2000;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(warm == 255 && cold == 0);
    now = 3000;
    animation_get_levels(&warm, &cold);
    assert(warm == 128 && cold == 127);
    lamp_set_animation_levels(warm, cold);
    assert(lamp_get_mode() == lamp_mode_warm);
    now = 60000;
    animation_update();
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 0);
    now = 180000;
    animation_update();
    assert(animation_is_illuminated());
    animation_start_feedback(reply_result_sent);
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
    animation_start_feedback(reply_result_failed);
    animation_get_levels(&warm, &cold);
    assert(warm == 0 && cold == 255);
    now += 300;
    animation_get_levels(&warm, &cold);
    assert(cold == 0);
    now += 150;
    animation_get_levels(&warm, &cold);
    assert(cold == 255);
    now += 450;
    animation_get_levels(&warm, &cold);
    assert(cold == 255);
    now += 450;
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
