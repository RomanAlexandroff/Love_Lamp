#pragma once

#include <Arduino.h>

namespace lamp_config
{
	constexpr char firmware_version[] = "0.1.0";
	constexpr char device_id[] = "xiao-esp32s3";
	constexpr char ota_manifest_url[] =
		"https://raw.githubusercontent.com/RomanAlexandroff/Love_Lamp/main/ota/"
		"manifest.json";

	constexpr uint8_t warm_led_pin = D0;
	constexpr uint8_t cold_led_pin = D1;
	constexpr uint8_t touch_pin = D4;

	constexpr int battery_adc_pin = -1;
	constexpr uint16_t provisioning_min_battery_mv = 0;
	constexpr float battery_divider_ratio = 0.0f;

	constexpr uint32_t touch_poll_interval_ms = 15;
	constexpr uint32_t long_touch_duration_ms = 1500;
	constexpr uint32_t touch_debounce_ms = 50;
	constexpr uint32_t touch_baseline_samples = 24;
	constexpr float touch_threshold_ratio = 0.06f;
	constexpr uint32_t touch_threshold_floor = 40;

	constexpr uint32_t telegram_poll_interval_ms = 10UL * 60UL * 1000UL;
	constexpr uint32_t wifi_association_timeout_ms = 15'000;
	constexpr uint32_t ota_check_interval_ms = 6UL * 60UL * 60UL * 1000UL;
	constexpr uint32_t ota_initial_delay_ms = 30'000;

	constexpr uint32_t communication_on_duration_ms = 60'000;
	constexpr uint32_t communication_off_duration_ms = 120'000;
	constexpr uint32_t communication_timeout_ms = 12UL * 60UL * 60UL * 1000UL;

	constexpr bool enable_deep_sleep = false;
	constexpr char provisioning_ap_prefix[] = "AffectionLamp-";
} // namespace lamp_config
