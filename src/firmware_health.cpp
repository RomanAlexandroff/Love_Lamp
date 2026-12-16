/**
 * @file
 * @brief Accepts a firmware update or asks the bootloader to undo it.
 */
#include "firmware.h"
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <sdkconfig.h>

#if !defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) || \
	!CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "The selected ESP32 bootloader build must enable app rollback."
#endif

/** @brief Confirm a new update only after the local startup checks pass. */
void firmware_health_validate(bool local_initialization_succeeded)
{
	const esp_partition_t *running_partition;
	esp_ota_img_states_t state;
	esp_err_t state_result;
	esp_err_t rollback_result;
	esp_err_t result;

	running_partition = esp_ota_get_running_partition();
	if (running_partition == nullptr)
	{
		diagnostics_log(diagnostic_error,
			"health",
			"Could not identify running firmware partition");
		return;
	}
	state_result = esp_ota_get_state_partition(running_partition, &state);
	if (state_result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"health",
			"Could not read running firmware state");
		return;
	}
	if (state != ESP_OTA_IMG_PENDING_VERIFY)
		return;
	if (!local_initialization_succeeded)
	{
		diagnostics_log(diagnostic_error,
			"health",
			"Local startup checks failed; rolling back firmware");
		rollback_result = esp_ota_mark_app_invalid_rollback_and_reboot();
		if (rollback_result != ESP_OK)
		{
			diagnostics_log(diagnostic_error,
				"health",
				"Could not mark firmware invalid for rollback");
			esp_restart();
		}
		return;
	}
	result = esp_ota_mark_app_valid_cancel_rollback();
	if (result != ESP_OK)
	{
		diagnostics_log(
			diagnostic_error, "health", "Could not confirm firmware health");
		esp_restart();
	}
	else
	{
		diagnostics_log(diagnostic_info,
			"health",
			"Local startup checks passed; firmware confirmed");
	}
}
