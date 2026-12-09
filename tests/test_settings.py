import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parent.parent


class SettingsTests(unittest.TestCase):
    def test_missing_and_saved_optional_strings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            for name in ("settings.cpp", "firmware.h"):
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
""")
            (path / "Preferences.h").write_text("""
#pragma once
#include <map>
#include "Arduino.h"
extern int missing_string_reads;
extern bool fail_uint_write;
class Preferences {
    std::map<std::string, std::string> strings;
    std::map<std::string, uint32_t> integers;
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
    uint8_t getUChar(const char *, uint8_t fallback) { return fallback; }
    uint64_t getULong64(const char *, uint64_t fallback) { return fallback; }
    bool getBool(const char *, bool fallback) { return fallback; }
    size_t putUInt(const char *key, uint32_t value) {
        if (fail_uint_write) return 0;
        integers[key] = value;
        return sizeof(value);
    }
    size_t putUChar(const char *, uint8_t) { return 1; }
    size_t putULong64(const char *, uint64_t) { return 1; }
    size_t putBool(const char *, bool) { return 1; }
    bool remove(const char *key) { return strings.erase(key) != 0; }
};
""")
            (path / "test.cpp").write_text("""
#include <cassert>
#include "firmware.h"
int missing_string_reads = 0;
bool fail_uint_write = false;
uint32_t esp_random() { return 0; }
void diagnostics_log(t_diagnostic_level, const char *, const char *, ...) {}

int main()
{
    assert(settings_begin());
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
    assert(settings_save_network("network", "", "token", "chat"));
    assert(settings_has_wifi_credentials());
    assert(settings_has_telegram_credentials());
    assert(settings_wifi_ssid() == "network");
    assert(settings_wifi_password().isEmpty());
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
