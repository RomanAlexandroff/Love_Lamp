import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class BatteryAdcTests(unittest.TestCase):
    def test_on_demand_average_and_read_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
            (path / "esp_adc").mkdir()
            for name in ("battery.cpp", "config.h", "firmware.h"):
                text = (ROOT / "src" / name).read_text()
                (path / name).write_text(text)
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
#include <cstring>
class String {};
uint32_t millis();
void delay(uint32_t);
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_0 = 0, ADC_CHANNEL_5 = 5 };
enum { ADC_UNIT_1, ADC_BITWIDTH_12, ADC_ATTEN_DB_12 };
""")
            (path / "esp_err.h").write_text("""
#pragma once
typedef int esp_err_t;
constexpr int ESP_OK = 0;
const char *esp_err_to_name(esp_err_t);
""")
            (path / "esp_adc" / "adc_oneshot.h").write_text("""
#pragma once
#include "esp_err.h"
#include "hal/adc_types.h"
typedef void *adc_oneshot_unit_handle_t;
struct adc_oneshot_unit_init_cfg_t { int unit_id; };
struct adc_oneshot_chan_cfg_t { int bitwidth; int atten; };
int adc_oneshot_new_unit(adc_oneshot_unit_init_cfg_t *, void **);
int adc_oneshot_config_channel(void *, adc_channel_t, adc_oneshot_chan_cfg_t *);
int adc_oneshot_del_unit(void *);
int adc_oneshot_read(void *, adc_channel_t, int *);
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "firmware.h"
#include "config.h"
#include "esp_adc/adc_oneshot.h"

static int reading = 799;
static int read_count = 0;
static int fail_at = 0;
static uint32_t delayed = 0;
static int errors = 0;
void delay(uint32_t ms) { delayed += ms; }
const char *esp_err_to_name(int) { return "error"; }
void diagnostics_log(t_diagnostic_level level, const char *, const char *, ...)
{ if (level == diagnostic_error) errors++; }
int adc_oneshot_new_unit(adc_oneshot_unit_init_cfg_t *, void **handle)
{ *handle = reinterpret_cast<void *>(1); return 0; }
int adc_oneshot_config_channel(void *, adc_channel_t, adc_oneshot_chan_cfg_t *)
{ return 0; }
int adc_oneshot_del_unit(void *) { return 0; }
int adc_oneshot_read(void *, adc_channel_t channel, int *out)
{ assert(channel == lamp_config::battery_adc_channel); read_count++;
  if (read_count == fail_at) return 1;
  *out = reading++; return 0; }
int main()
{
    int current = -1;
    assert(!battery_get_raw(&current));
    battery_begin();
    assert(read_count == 0 && delayed == 0);
    assert(!battery_get_raw(nullptr) && read_count == 0);
    assert(battery_get_raw(&current) && current == 801);
    assert(read_count == 5 && delayed == 400);
    fail_at = 8;
    assert(!battery_get_raw(&current) && current == 801);
    assert(read_count == 8 && errors == 3);
    fail_at = 0;
    assert(battery_get_raw(&current) && current == 808);
    assert(read_count == 13);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "battery.cpp"), str(path / "test.cpp"),
                 "-o", str(path / "battery_test")],
                check=True,
            )
            subprocess.run([str(path / "battery_test")], check=True)


if __name__ == "__main__":
    unittest.main()
