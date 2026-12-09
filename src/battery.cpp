#include "firmware.h"
#include <esp_adc/adc_oneshot.h>
#include <esp_err.h>
#include "config.h"

static adc_oneshot_unit_handle_t g_battery_adc = nullptr;
static uint32_t g_battery_sample_at = 0;
static uint32_t g_battery_total = 0;
static uint8_t g_battery_samples = 0;
static int g_battery_average = 0;
static bool g_battery_valid = false;
static bool g_battery_logged = false;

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
	g_battery_sample_at = millis() - lamp_config::battery_sample_interval_ms;
}

void battery_update(void)
{
	int sample;
	esp_err_t result;

	if (g_battery_adc == nullptr ||
		millis() - g_battery_sample_at <
			lamp_config::battery_sample_interval_ms)
		return;
	g_battery_sample_at = millis();
	result = adc_oneshot_read(
		g_battery_adc, lamp_config::battery_adc_channel, &sample);
	if (result != ESP_OK)
	{
		g_battery_valid = false;
		g_battery_total = 0;
		g_battery_samples = 0;
		diagnostics_log(diagnostic_error,
			"battery",
			"Battery ADC read failed: %s",
			esp_err_to_name(result));
		return;
	}
	g_battery_total += sample;
	g_battery_samples++;
	if (g_battery_samples == lamp_config::battery_samples)
	{
		g_battery_average = g_battery_total / g_battery_samples;
		g_battery_valid = true;
		g_battery_total = 0;
		g_battery_samples = 0;
		if (!g_battery_logged)
		{
			diagnostics_log(diagnostic_info,
				"battery",
				"Average ADC reading: %d (raw 12-bit count)",
				g_battery_average);
			g_battery_logged = true;
		}
	}
}

bool battery_get_raw(int *reading)
{
	if (reading == nullptr || !g_battery_valid)
		return (false);
	*reading = g_battery_average;
	return (true);
}

bool battery_provisioning_power_available(void)
{
	return (g_battery_valid &&
		g_battery_average >= lamp_config::provisioning_min_battery_raw);
}
