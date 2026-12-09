#include "firmware.h"
#include <esp_sleep.h>
#include "config.h"

void power_update(void)
{
	bool network_ready;
	esp_err_t result;

	static uint32_t idle_since = 0;

	if (lamp_get_mode() != lamp_mode_off || animation_is_active() ||
		animation_feedback_is_active() ||
		touch_is_pressed() || wifi_provisioning_is_active() ||
		!ota_sleep_ready())
	{
		idle_since = millis();
		return;
	}
	if (millis() - idle_since < lamp_config::sleep_idle_delay_ms)
		return;
	network_ready = wifi_is_connected() && wifi_time_is_synchronized();
	if (!network_ready && millis() < lamp_config::sleep_network_timeout_ms)
		return;
	if (!telegram_prepare_sleep(network_ready))
		return;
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
		touch_cancel_sleep();
		telegram_cancel_sleep();
		return;
	}
	diagnostics_log(diagnostic_info, "power", "Entering deep sleep");
	Serial.flush();
	esp_deep_sleep_start();
}
