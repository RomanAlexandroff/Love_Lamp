#include "firmware.h"
#include <esp_adc/adc_oneshot.h>
#include <esp_err.h>
#include "config.h"

static adc_oneshot_unit_handle_t g_battery_adc = nullptr;

void battery_begin(void)
{
	adc_oneshot_unit_init_cfg_t unit_config;
	adc_oneshot_chan_cfg_t channel_config;
	esp_err_t result;

	memset(&unit_config, 0, sizeof(unit_config));
	unit_config.unit_id = ADC_UNIT_1;
	result = adc_oneshot_new_unit(&unit_config, &g_battery_adc);
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"battery",
			"Could not initialize ADC1: %s",
			esp_err_to_name(result));
		return;
	}
	memset(&channel_config, 0, sizeof(channel_config));
	channel_config.bitwidth = ADC_BITWIDTH_12;
	channel_config.atten = ADC_ATTEN_DB_12;
	result = adc_oneshot_config_channel(
		g_battery_adc, lamp_config::battery_adc_channel, &channel_config);
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"battery",
			"Could not configure battery ADC: %s",
			esp_err_to_name(result));
		result = adc_oneshot_del_unit(g_battery_adc);
		if (result != ESP_OK)
			diagnostics_log(diagnostic_error,
				"battery",
				"Could not release ADC1: %s",
				esp_err_to_name(result));
		g_battery_adc = nullptr;
		return;
	}
}

bool battery_get_raw(int *reading)
{
	uint32_t total;
	uint8_t i;
	int sample;
	esp_err_t result;

	if (reading == nullptr || g_battery_adc == nullptr)
	{
		diagnostics_log(diagnostic_error,
			"battery",
			"Battery measurement unavailable");
		return (false);
	}
	total = 0;
	for (i = 0; i < lamp_config::battery_samples; ++i)
	{
		if (i != 0)
			delay(lamp_config::battery_sample_interval_ms);
		result = adc_oneshot_read(
			g_battery_adc, lamp_config::battery_adc_channel, &sample);
		if (result != ESP_OK)
		{
			diagnostics_log(diagnostic_error,
				"battery",
				"Battery ADC read failed: %s",
				esp_err_to_name(result));
			return (false);
		}
		total += sample;
	}
	*reading = total / lamp_config::battery_samples;
	return (true);
}
