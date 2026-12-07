import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class LightAnimationTests(unittest.TestCase):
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
    assert(output[D0] == 255 && output[D1] == 0);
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
    now = 12UL * 60UL * 60UL * 1000UL;
    animation_update();
    assert(!animation_is_active());
    assert(!animation_get_levels(&warm, &cold));
    lamp_set_mode(lamp_get_mode());
    assert(output[D0] == 255 && output[D1] == 0);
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
