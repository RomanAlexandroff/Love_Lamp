import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class BatteryAdcTests(unittest.TestCase):
    def test_raw_threshold_and_read_failure(self):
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
#include <cstdarg>
#include <cstring>
#include "firmware.h"
#include "config.h"
#include "esp_adc/adc_oneshot.h"

static uint32_t now = 0;
static int reading = 799;
static bool fail_read = false;
static int measurement_logs = 0;
static int logged_average = -1;
uint32_t millis() { return now; }
const char *esp_err_to_name(int) { return "error"; }
void diagnostics_log(t_diagnostic_level level, const char *component,
    const char *format, ...)
{
    if (std::strcmp(format, "Average ADC reading: %d (raw 12-bit count)") != 0)
        return;
    assert(level == diagnostic_info && std::strcmp(component, "battery") == 0);
    va_list args;
    va_start(args, format);
    logged_average = va_arg(args, int);
    va_end(args);
    measurement_logs++;
}
int adc_oneshot_new_unit(adc_oneshot_unit_init_cfg_t *, void **handle)
{ *handle = reinterpret_cast<void *>(1); return 0; }
int adc_oneshot_config_channel(void *, adc_channel_t, adc_oneshot_chan_cfg_t *)
{ return 0; }
int adc_oneshot_del_unit(void *) { return 0; }
int adc_oneshot_read(void *, adc_channel_t, int *out)
{ if (fail_read) return 1; *out = reading; return 0; }
void sample()
{ now += 100; battery_update(); }
int main()
{
    int current = -1;
    battery_begin();
    assert(!battery_get_raw(&current));
    assert(!battery_provisioning_power_available());
    fail_read = true;
    sample();
    assert(measurement_logs == 0);
    fail_read = false;
    for (int i = 0; i < 4; i++) sample();
    assert(measurement_logs == 0);
    sample();
    assert(measurement_logs == 1 && logged_average == 799);
    assert(battery_get_raw(&current) && current == 799);
    assert(battery_provisioning_power_available() ==
        (799 >= lamp_config::provisioning_min_battery_raw));
    for (int i = 0; i < 4; i++) sample();
    reading = 804;
    sample();
    assert(battery_provisioning_power_available());
    fail_read = true;
    sample();
    assert(!battery_provisioning_power_available());
    assert(!battery_get_raw(&current));
    fail_read = false;
    reading = 800;
    for (int i = 0; i < 4; i++) sample();
    assert(!battery_provisioning_power_available());
    sample();
    assert(battery_provisioning_power_available());
    assert(battery_get_raw(&current) && current == 800);
    assert(measurement_logs == 1 && logged_average == 799);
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
