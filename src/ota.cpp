#include "firmware.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ctype.h>
#include <esp_rtc_time.h>
#include <esp_sleep.h>
#include <mbedtls/sha256.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "config.h"

namespace
{
RTC_DATA_ATTR uint64_t next_check_us = 0;
RTC_DATA_ATTR bool dark_sleep_request_pending = false;
volatile bool task_running = false;
bool request_pending = false;
bool worker_requested = false;

bool ota_parse_version(const char *version, uint32_t parts[3])
{
	unsigned int major;
	unsigned int minor;
	unsigned int patch;
	char trailing;

	major = 0;
	minor = 0;
	patch = 0;
	trailing = '\0';
	if (sscanf(version, "%u.%u.%u%c", &major, &minor, &patch, &trailing) != 3)
	{
		return (false);
	}
	parts[0] = major;
	parts[1] = minor;
	parts[2] = patch;
	return (true);
}

void ota_digest_to_hex(const uint8_t digest[32], char output[65])
{
	size_t i;

	for (i = 0; i < 32; ++i)
	{
		snprintf(output + i * 2, 3, "%02x", digest[i]);
	}
	output[64] = '\0';
}

void ota_configure_tls(WiFiClientSecure *client)
{
	client->setTimeout(10'000);
	client->setHandshakeTimeout(20);
	client->useBuiltinCACertBundle();
}

bool ota_is_sha256(const char *value)
{
	size_t i;
	char character;

	if (value == nullptr || strlen(value) != 64)
	{
		return (false);
	}
	for (i = 0; i < 64; ++i)
	{
		character = value[i];
		if (!((character >= '0' && character <= '9') ||
				(character >= 'a' && character <= 'f') ||
				(character >= 'A' && character <= 'F')))
		{
			return (false);
		}
	}
	return (true);
}

bool ota_is_newer_version(const char *candidate)
{
	uint32_t candidate_parts[3];
	uint32_t current_parts[3];
	size_t i;

	if (!ota_parse_version(candidate, candidate_parts) ||
		!ota_parse_version(lamp_config::firmware_version, current_parts))
	{
		diagnostics_log(diagnostic_error,
			"ota",
			"Firmware version must use major.minor.patch format");
		return (false);
	}
	for (i = 0; i < 3; ++i)
	{
		if (candidate_parts[i] != current_parts[i])
		{
			return (candidate_parts[i] > current_parts[i]);
		}
	}
	return (false);
}

bool ota_digest_matches(const char *expected, const char *actual)
{
	size_t i;

	for (i = 0; i < 64; ++i)
	{
		if (tolower(static_cast<unsigned char>(expected[i])) !=
			tolower(static_cast<unsigned char>(actual[i])))
		{
			return (false);
		}
	}
	return (true);
}

bool ota_install_firmware(
	const char *url, uint32_t expected_size, const char *expected_sha256)
{
	uint32_t free_space;
	uint32_t maximum_image_size;
	WiFiClientSecure client;
	HTTPClient http;
	int status;
	mbedtls_sha256_context sha;
	bool success;
	uint32_t downloaded;
	uint8_t buffer[1024];
	NetworkClient *stream;
	size_t available;
	size_t bytes_to_read;
	int bytes_read;
	uint8_t digest[32];
	char digest_hex[65];

	free_space = ESP.getFreeSketchSpace();
	if (free_space <= 0x1000U)
	{
		diagnostics_log(
			diagnostic_error, "ota", "No usable inactive OTA partition space");
		return (false);
	}
	maximum_image_size = (free_space - 0x1000U) & 0xFFFFF000U;
	if (expected_size > maximum_image_size)
	{
		diagnostics_log(diagnostic_error,
			"ota",
			"Firmware is larger than the inactive OTA slot");
		return (false);
	}

	ota_configure_tls(&client);
	if (!http.begin(client, String(url)))
	{
		diagnostics_log(
			diagnostic_error, "ota", "Could not initialize firmware download");
		return (false);
	}
	http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
	http.setTimeout(30'000);
	status = http.GET();
	if (status != HTTP_CODE_OK)
	{
		http.end();
		diagnostics_log(
			diagnostic_warning, "ota", "Firmware download request failed");
		return (false);
	}
	if (http.getSize() != static_cast<int>(expected_size))
	{
		http.end();
		diagnostics_log(diagnostic_error,
			"ota",
			"Firmware content length does not match manifest");
		return (false);
	}

	if (!Update.begin(expected_size, U_FLASH))
	{
		http.end();
		diagnostics_log(diagnostic_error,
			"ota",
			"Could not begin update in inactive partition");
		return (false);
	}

	mbedtls_sha256_init(&sha);
	success = mbedtls_sha256_starts(&sha, 0) == 0;
	downloaded = 0;
	stream = http.getStreamPtr();
	while (success && downloaded < expected_size)
	{
		available = stream->available();
		if (available == 0)
		{
			if (!http.connected())
			{
				success = false;
				break;
			}
			delay(1);
			continue;
		}

		bytes_to_read = min(available,
			static_cast<size_t>(
				min<uint32_t>(sizeof(buffer), expected_size - downloaded)));
		bytes_read = stream->readBytes(buffer, bytes_to_read);
		if (bytes_read <= 0 ||
			Update.write(buffer, static_cast<size_t>(bytes_read)) !=
				static_cast<size_t>(bytes_read) ||
			mbedtls_sha256_update(
				&sha, buffer, static_cast<size_t>(bytes_read)) != 0)
		{
			success = false;
			break;
		}
		downloaded += static_cast<uint32_t>(bytes_read);
	}

	if (success && downloaded == expected_size &&
		mbedtls_sha256_finish(&sha, digest) == 0)
	{
		ota_digest_to_hex(digest, digest_hex);
		success = ota_digest_matches(expected_sha256, digest_hex);
	}
	else
	{
		success = false;
	}
	mbedtls_sha256_free(&sha);
	http.end();

	if (!success)
	{
		Update.abort();
		diagnostics_log(diagnostic_error,
			"ota",
			"Firmware size or SHA-256 verification failed");
		return (false);
	}
	if (!Update.end(true) || !Update.isFinished())
	{
		Update.abort();
		diagnostics_log(
			diagnostic_error, "ota", "Firmware could not be finalized");
		return (false);
	}

	diagnostics_log(
		diagnostic_info, "ota", "Verified firmware installed; rebooting");
	telegram_send_status("OTA firmware verified and installed; rebooting.");
	delay(250);
	ESP.restart();
	return (true);
}

bool ota_check_manifest_and_install(bool requested)
{
	WiFiClientSecure client;
	HTTPClient http;
	int status;
	JsonDocument manifest;
	DeserializationError error;
	JsonObjectConst entry;
	const char *version;
	const char *url;
	const char *checksum;
	uint32_t size;

	ota_configure_tls(&client);
	if (!http.begin(client, lamp_config::ota_manifest_url))
	{
		diagnostics_log(
			diagnostic_error, "ota", "Could not initialize manifest request");
		return (false);
	}
	http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
	http.setTimeout(15'000);
	status = http.GET();
	if (status != HTTP_CODE_OK)
	{
		http.end();
		diagnostics_log(diagnostic_warning, "ota", "Manifest download failed");
		return (false);
	}

	error = deserializeJson(manifest, http.getStream());
	http.end();
	if (error || manifest["schema_version"] != 1)
	{
		diagnostics_log(
			diagnostic_error, "ota", "Manifest is invalid or unsupported");
		return (false);
	}

	entry = manifest["devices"][lamp_config::device_id];
	if (entry.isNull())
	{
		entry = manifest["default"].as<JsonObjectConst>();
	}
	if (entry.isNull())
	{
		diagnostics_log(diagnostic_warning,
			"ota",
			"Manifest has no matching firmware entry");
		return (false);
	}
	if (!(entry["enabled"] | false))
	{
		if (requested)
			telegram_send_status("OTA updates are disabled in the manifest.");
		return (true);
	}

	version = entry["version"] | "";
	url = entry["url"] | "";
	checksum = entry["sha256"] | "";
	size = entry["size"] | 0;
	if (strncmp(url, "https://", 8) != 0 || size == 0 ||
		!ota_is_sha256(checksum) || version[0] == '\0')
	{
		diagnostics_log(diagnostic_error,
			"ota",
			"Enabled manifest entry is missing valid download metadata");
		return (false);
	}
	if (!ota_is_newer_version(version))
	{
		if (requested)
			telegram_send_status("No newer OTA firmware is available.");
		return (true);
	}

	diagnostics_log(
		diagnostic_info, "ota", "New firmware available: %s", version);
	telegram_send_status("New OTA firmware found; downloading and verifying.");
	return (ota_install_firmware(url, size, checksum));
}

void ota_worker(void *context)
{
	bool requested;

	(void)context;
	requested = worker_requested;
	if (requested)
		telegram_send_status("Starting OTA update check.");
	if (!ota_check_manifest_and_install(requested))
		telegram_send_status("OTA check or installation failed; see Serial log.");
	task_running = false;
	vTaskDelete(nullptr);
}
} // namespace

void ota_begin(void)
{
	if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER &&
		esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TOUCHPAD)
	{
		next_check_us = esp_rtc_get_time_us() +
			static_cast<uint64_t>(lamp_config::ota_initial_delay_ms) * 1000;
	}
	request_pending = animation_dark_sleep_wakeup() &&
		dark_sleep_request_pending;
	dark_sleep_request_pending = false;
}

void ota_request(void)
{
	request_pending = true;
}

void ota_update(bool network_ready, bool application_busy)
{
	BaseType_t created;
	bool requested;
	uint64_t now;

	if (!network_ready || application_busy || task_running)
	{
		return;
	}

	now = esp_rtc_get_time_us();
	if (!request_pending && now < next_check_us)
	{
		return;
	}

	next_check_us = now +
		static_cast<uint64_t>(lamp_config::ota_check_interval_ms) * 1000;
	task_running = true;
	requested = request_pending;
	request_pending = false;
	worker_requested = requested;
	created = xTaskCreate(ota_worker, "ota", 16'384, nullptr, 1, nullptr);
	if (created != pdPASS)
	{
		task_running = false;
		next_check_us = now +
			static_cast<uint64_t>(lamp_config::ota_initial_delay_ms) * 1000;
		request_pending = requested;
		diagnostics_log(diagnostic_error, "ota", "Could not start OTA worker");
	}
}

bool ota_sleep_ready(void)
{
	return (!task_running && !request_pending);
}

bool ota_dark_sleep_ready(void)
{
	return (!task_running);
}

void ota_prepare_dark_sleep(void)
{
	dark_sleep_request_pending = request_pending;
}

bool ota_network_needed(void)
{
	return (request_pending || esp_rtc_get_time_us() >= next_check_us);
}
