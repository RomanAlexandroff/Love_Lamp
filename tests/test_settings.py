import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class SettingsTests(unittest.TestCase):
    def test_missing_and_saved_optional_strings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            (path / "hal").mkdir()
            for name in ("settings.cpp", "firmware.h", "config.h"):
                (path / name).write_text((ROOT / "src" / name).read_text())
            (path / "Arduino.h").write_text("""
#pragma once
#include <cstdint>
#include <string>
class String : public std::string {
public:
    using std::string::string;
    using std::string::operator+=;
    String(const std::string &value) : std::string(value) {}
    bool isEmpty() const { return empty(); }
};
uint32_t esp_random();
constexpr uint8_t D0 = 1, D1 = 2, D4 = 5;
""")
            (path / "hal" / "adc_types.h").write_text("""
#pragma once
enum adc_channel_t { ADC_CHANNEL_0 = 0, ADC_CHANNEL_5 = 5 };
""")
            (path / "Preferences.h").write_text("""
#pragma once
#include <map>
#include "Arduino.h"
extern int missing_string_reads;
extern bool fail_uint_write;
extern bool fail_uchar_write;
extern bool fail_string_write;
extern std::map<std::string, uint32_t> stored_integers;
class Preferences {
    std::map<std::string, std::string> strings;
    std::map<std::string, uint32_t> &integers = stored_integers;
public:
    bool begin(const char *, bool) { return true; }
    bool isKey(const char *key) {
        return strings.count(key) != 0 || integers.count(key) != 0;
    }
    String getString(const char *key, const String &fallback) {
        if (!isKey(key)) { missing_string_reads++; return fallback; }
        return String(strings[key]);
    }
    size_t putString(const char *key, const char *value) {
        if (fail_string_write) return 0;
        strings[key] = value;
        return strings[key].size() + 1;
    }
    size_t putString(const char *key, const String &value) {
        return putString(key, value.c_str());
    }
    uint32_t getUInt(const char *key, uint32_t fallback) {
        if (integers.count(key)) return integers[key];
        return fallback;
    }
    uint8_t getUChar(const char *key, uint8_t fallback) {
        if (integers.count(key)) return integers[key];
        return fallback;
    }
    uint64_t getULong64(const char *, uint64_t fallback) { return fallback; }
    bool getBool(const char *, bool fallback) { return fallback; }
    size_t putUInt(const char *key, uint32_t value) {
        if (fail_uint_write) return 0;
        integers[key] = value;
        return sizeof(value);
    }
    size_t putUChar(const char *key, uint8_t value) {
        if (fail_uchar_write) return 0;
        integers[key] = value;
        return 1;
    }
    size_t putULong64(const char *, uint64_t) { return 1; }
    size_t putBool(const char *, bool) { return 1; }
    bool remove(const char *key) { return strings.erase(key) != 0; }
};
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include <map>
#include <string>
#include "firmware.h"
std::map<std::string, uint32_t> stored_integers;
int missing_string_reads = 0;
bool fail_uint_write = false;
bool fail_uchar_write = false;
bool fail_string_write = false;
uint32_t esp_random() { return 0; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}

int main()
{
    uint32_t baseline = 0;
    assert(settings_begin());
    assert(settings_animation() == 0);
    stored_integers["animation"] = 19;
    assert(settings_animation() == 6);
    stored_integers["animation"] = 29;
    assert(settings_animation() == 10);
    stored_integers["animation"] = 1;
    assert(settings_animation() == 0);
    stored_integers["animation"] = 255;
    assert(settings_animation() == 0);
    stored_integers["animation_v2"] = 6;
    assert(settings_animation() == 6);
    stored_integers["animation_v2"] = 12;
    assert(settings_animation() == 11);
    stored_integers["animation_v2"] = 11;
    assert(settings_animation() == 0);
    stored_integers["animation_v2"] = 13;
    assert(settings_animation() == 0);
    assert(!settings_set_animation(12));
    assert(settings_set_animation(11));
    assert(settings_begin() && settings_animation() == 11);
    fail_uchar_write = true;
    assert(!settings_set_animation(2));
    assert(settings_animation() == 11);
    fail_uchar_write = false;
    assert(settings_set_animation(6));
    assert(settings_begin() && settings_animation() == 6);
    assert(!settings_touch_baseline(&baseline));
    assert(settings_set_touch_baseline(1000));
    assert(!settings_set_touch_baseline(2000));
    assert(settings_begin() && settings_touch_baseline(&baseline));
    assert(baseline == 1000);
    assert(settings_touch_sensitivity() == 100);
    assert(settings_long_touch_duration() == 900);
    assert(!settings_set_touch_sensitivity(49));
    assert(!settings_set_touch_sensitivity(151));
    assert(settings_set_touch_sensitivity(150));
    assert(!settings_set_long_touch_duration(99));
    assert(!settings_set_long_touch_duration(5000));
    assert(settings_set_long_touch_duration(1200));
    assert(settings_begin() && settings_touch_sensitivity() == 150);
    assert(settings_long_touch_duration() == 1200);
    assert(settings_brightness() == 100);
    assert(settings_set_brightness(0));
    assert(settings_begin() && settings_brightness() == 0);
    assert(settings_set_brightness(75));
    assert(!settings_set_brightness(101));
    fail_uchar_write = true;
    assert(!settings_set_brightness(50));
    assert(settings_brightness() == 75);
    fail_uchar_write = false;
    assert(settings_pending_acknowledgements() == 0);
    assert(!settings_remove_acknowledgement());
    assert(settings_add_acknowledgement());
    assert(settings_add_acknowledgement());
    assert(settings_pending_acknowledgements() == 2);
    fail_uint_write = true;
    assert(!settings_add_acknowledgement());
    assert(!settings_remove_acknowledgement());
    assert(settings_pending_acknowledgements() == 2);
    fail_uint_write = false;
    assert(settings_remove_acknowledgement());
    assert(settings_pending_acknowledgements() == 1);
    assert(settings_begin());
    assert(settings_pending_acknowledgements() == 1);
    assert(settings_remove_acknowledgement());
    assert(settings_pending_acknowledgements() == 0);
    for (int i = 0; i < 10; ++i) {
        assert(!settings_has_wifi_credentials());
        assert(!settings_has_telegram_credentials());
        assert(settings_pending_reply().isEmpty());
    }
    assert(missing_string_reads == 0);
    assert(settings_save_network("network", "password", "token", "chat"));
    assert(settings_has_wifi_credentials());
    assert(settings_has_telegram_credentials());
    assert(settings_wifi_ssid() == "network");
    assert(settings_save_network("", "", "", "new-chat"));
    assert(settings_wifi_ssid() == "network");
    assert(settings_wifi_password() == "password");
    assert(settings_telegram_token() == "token");
    assert(settings_telegram_chat_id() == "new-chat");
    assert(settings_save_network("", "new-password", "", ""));
    assert(settings_wifi_password() == "new-password");
    assert(settings_telegram_chat_id() == "new-chat");
    assert(settings_save_network("new-network", "", "new-token", ""));
    assert(settings_wifi_ssid() == "new-network");
    assert(settings_wifi_password() == "new-password");
    assert(settings_telegram_token() == "new-token");
    assert(settings_telegram_chat_id() == "new-chat");
    assert(settings_save_network("", "", "", ""));
    fail_string_write = true;
    assert(!settings_save_network("", "", "", "not-saved"));
    assert(settings_telegram_chat_id() == "new-chat");
    fail_string_write = false;
    assert(settings_append_pending_reply("hello"));
    assert(settings_pending_reply() == "hello");
    settings_clear_pending_reply();
    assert(settings_pending_reply().isEmpty());
    assert(missing_string_reads == 0);
}
""")
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(path),
                 str(path / "settings.cpp"), str(path / "test.cpp"),
                 "-o", str(path / "settings_test")],
                check=True,
            )
            subprocess.run([str(path / "settings_test")], check=True)


if __name__ == "__main__":
    unittest.main()
