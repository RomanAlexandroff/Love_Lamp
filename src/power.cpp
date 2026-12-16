/**
 * @file
 * @brief Decides when the lamp can sleep and prepares it to wake.
 */
#include "firmware.h"
#include <esp_sleep.h>
#include <esp_system.h>
#include "config.h"

/** @brief Use the faster CPU speed needed for network work. */
bool power_network_frequency(void)
{
	if (!lamp_config::power_manual_frequency_enabled)
		return (true);
	if (setCpuFrequencyMhz(lamp_config::power_network_cpu_mhz))
		return (true);
	diagnostics_log(diagnostic_error, "power",
		"Could not set network CPU frequency");
	return (false);
}

/** @brief Request the lower CPU speed used after Wi-Fi stops. */
void power_idle_frequency(void)
{
	if (!lamp_config::power_manual_frequency_enabled)
		return;
	if (!setCpuFrequencyMhz(lamp_config::power_idle_cpu_mhz))
		diagnostics_log(diagnostic_error, "power",
			"Could not set idle CPU frequency");
}

/** @brief Keep the lamp dark and sleep after a low-voltage reset. */
void power_handle_brownout(void)
{
	esp_err_t result;

	if (esp_reset_reason() != ESP_RST_BROWNOUT)
		return;
	diagnostics_log(diagnostic_error, "power",
		"Brownout reset: battery is depleted; lamp off");
	settings_set_lamp_mode(lamp_mode_off);
	if (!lamp_hold_dark_for_sleep())
		return;
	power_idle_frequency();
	result = esp_sleep_enable_timer_wakeup(
		static_cast<uint64_t>(lamp_config::brownout_sleep_ms) * 1000);
	if (result != ESP_OK)
		return;
	if (touch_begin())
		touch_prepare_sleep();
	Serial.flush();
	esp_deep_sleep_start();
}

/** @brief Say whether a timer or touch woke the lamp from sleep. */
bool power_deep_sleep_wakeup(void)
{
	esp_sleep_wakeup_cause_t cause;

	cause = esp_sleep_get_wakeup_cause();
	return (cause == ESP_SLEEP_WAKEUP_TIMER ||
		cause == ESP_SLEEP_WAKEUP_TOUCHPAD);
}

/**
 * @brief Sleep when the lamp has no work that must stay awake.
 *
 * Keep dimmed lights running in light sleep; use deep sleep where possible.
 */
void power_update(void)
{
	bool network_ready;
	bool dark_sleep;
	bool lit;
	bool light_sleep;
	uint32_t dark_remaining;
	esp_err_t result;

	static uint32_t idle_since = 0;

	dark_remaining = animation_dark_sleep_remaining_ms();
	dark_sleep = dark_remaining > 0;
	lit = lamp_get_mode() != lamp_mode_off;
	// Deep sleep can hold a pin on or off, but dim light needs PWM.
	light_sleep = lit && lamp_get_brightness() != 100;
	if (animation_feedback_is_active() || animation_preview_is_active() ||
		touch_is_pressed() || wifi_provisioning_is_active() ||
		(dark_sleep && !ota_dark_sleep_ready()) ||
		(!dark_sleep && (animation_is_active() || !ota_sleep_ready() ||
			(lit && light_sleep &&
				!lamp_config::power_lit_light_sleep_enabled) ||
			(lit && !light_sleep &&
				!lamp_config::power_lit_deep_sleep_enabled))))
	{
		idle_since = millis();
		return;
	}
	if (!dark_sleep &&
		millis() - idle_since < lamp_config::sleep_idle_delay_ms)
		return;
	network_ready = wifi_is_connected() && wifi_time_is_synchronized();
	if (!dark_sleep && !network_ready &&
		(telegram_network_needed() || ota_network_needed()) &&
		millis() < lamp_config::sleep_network_timeout_ms)
		return;
	if (!telegram_prepare_sleep(network_ready && !dark_sleep))
		return;
	// During an animation's dark pause, wake when that pause should end.
	if (dark_sleep)
		result = esp_sleep_enable_timer_wakeup(
			static_cast<uint64_t>(dark_remaining) * 1000);
	else
		result = esp_sleep_enable_timer_wakeup(telegram_sleep_interval_us());
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"power",
			"Could not configure timer wake: %s",
			esp_err_to_name(result));
		telegram_cancel_sleep();
		return;
	}
	if (!touch_prepare_sleep())
	{
		telegram_cancel_sleep();
		return;
	}
	if (!wifi_stop_for_sleep())
	{
		// Disable touch wake and unlock Telegram if Wi-Fi stays on.
		touch_cancel_sleep();
		telegram_cancel_sleep();
		return;
	}
	telegram_update(false);
	power_idle_frequency();
	if (dark_sleep)
	{
		animation_prepare_dark_sleep();
		ota_prepare_dark_sleep();
	}
	if (!dark_sleep && lit && !light_sleep &&
		!lamp_prepare_lit_deep_sleep())
	{
		touch_cancel_sleep();
		telegram_cancel_sleep();
		return;
	}
	if (!dark_sleep && light_sleep)
	{
		diagnostics_log(diagnostic_info, "power", "Entering light sleep");
		Serial.flush();
		result = esp_light_sleep_start();
		touch_cancel_sleep();
		if (result == ESP_OK)
		{
			touch_resume_light_sleep();
			touch_capture_wake();
			wifi_defer_after_light_sleep();
		}
		else
			diagnostics_log(diagnostic_error, "power",
				"Could not enter light sleep: %s", esp_err_to_name(result));
		telegram_cancel_sleep();
		idle_since = millis();
		return;
	}
	diagnostics_log(diagnostic_info, "power", "Entering deep sleep");
	Serial.flush();
	esp_deep_sleep_start();
}
