#pragma once

#include <Arduino.h>
#include <hal/adc_types.h>

namespace lamp_config
{
	constexpr char firmware_version[] = "0.1.10";
	constexpr char device_id[] = "xiao-esp32s3";
	constexpr char ota_manifest_url[] =
		"https://raw.githubusercontent.com/RomanAlexandroff/Love_Lamp/main/ota/"
		"manifest.json";

	constexpr uint8_t 	cold_led_pin = D0;
	constexpr uint8_t 	warm_led_pin = D1;
	constexpr uint8_t 	touch_pin = D4;
	constexpr uint32_t	led_pwm_frequency_hz = 5000;
	constexpr uint8_t 	led_pwm_resolution_bits = 8;
	constexpr bool		power_manual_frequency_enabled = true;
	constexpr bool		power_lit_deep_sleep_enabled = true;
	constexpr bool		power_lit_light_sleep_enabled = true;
	constexpr uint32_t	power_idle_cpu_mhz = 10;
	constexpr uint32_t	power_network_cpu_mhz = 160;

	constexpr adc_channel_t	battery_adc_channel = ADC_CHANNEL_5;
	constexpr uint16_t 		provisioning_min_battery_raw = 0;
	constexpr uint8_t 		battery_samples = 5;
	constexpr uint32_t 		battery_sample_interval_ms = 100;

	constexpr uint32_t 	touch_poll_interval_ms = 15;
	constexpr uint32_t 	long_touch_duration_ms = 900;
	constexpr uint32_t 	provisioning_touch_duration_ms = 5000;
	constexpr uint32_t 	long_touch_min_ms = 200;
	constexpr uint32_t 	touch_sensitivity_min = 50;
	constexpr uint32_t 	touch_sensitivity_default = 100;
	constexpr uint32_t 	touch_sensitivity_max = 150;
	constexpr uint32_t 	touch_debounce_ms = 50;
	constexpr uint32_t 	touch_release_debounce_ms = 60;
	constexpr uint32_t 	touch_baseline_samples = 24;
	constexpr float 	touch_threshold_ratio = 0.06f;
	constexpr uint32_t 	touch_threshold_floor = 40;
	constexpr bool 		touch_debug_logging = false;
	constexpr uint32_t 	touch_debug_interval_ms = 250;

	constexpr uint32_t 	telegram_poll_interval_ms = 10UL * 60UL * 1000UL;
	constexpr uint32_t 	wifi_association_timeout_ms = 15'000;
	constexpr uint32_t 	ota_check_interval_ms = 6UL * 60UL * 60UL * 1000UL;
	constexpr uint32_t 	ota_initial_delay_ms = 30'000;

	constexpr uint32_t 	communication_initial_on_duration_ms = 180'000;
	constexpr uint32_t 	communication_on_duration_ms = 60'000;
	constexpr uint32_t 	communication_off_duration_ms = 120'000;
	constexpr uint32_t 	communication_timeout_ms = 12UL * 60UL * 60UL * 1000UL;
	constexpr uint8_t 	animation_count = 12;

	constexpr uint32_t 	sleep_idle_delay_ms = 35'000;
	constexpr uint32_t 	sleep_network_timeout_ms = 60'000;
	constexpr uint32_t 	brownout_sleep_ms = 30UL * 60UL * 1000UL;
	constexpr char 		provisioning_ap_name[] = "White Love Lamp";
	constexpr uint32_t 	provisioning_timeout_ms = 120'000;
} // namespace lamp_config
