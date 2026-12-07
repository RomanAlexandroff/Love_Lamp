#include "firmware.h"
#include "config.h"

void battery_begin(void)
{
	if (lamp_config::battery_adc_pin < 0 ||
		lamp_config::battery_divider_ratio <= 0.0f)
	{
		return;
	}
	pinMode(lamp_config::battery_adc_pin, INPUT);
	analogReadResolution(12);
}

int32_t battery_voltage_millivolts(void)
{
	uint32_t pin_millivolts;

	if (lamp_config::battery_adc_pin < 0 ||
		lamp_config::battery_divider_ratio <= 0.0f)
	{
		return (-1);
	}
	pin_millivolts = analogReadMilliVolts(lamp_config::battery_adc_pin);
	return (static_cast<int32_t>(
		pin_millivolts * lamp_config::battery_divider_ratio));
}

bool battery_provisioning_power_available(void)
{
	int32_t voltage;

	voltage = battery_voltage_millivolts();
	return (lamp_config::provisioning_min_battery_mv > 0 && voltage >= 0 &&
		voltage >= lamp_config::provisioning_min_battery_mv);
}
