#include "firmware.h"
#include "config.h"

static t_lamp_mode g_lamp_mode = lamp_mode_off;

static void lamp_write_channels(bool warm, bool cold)
{
	uint8_t warm_level;
	uint8_t cold_level;

	warm_level = LOW;
	if (warm)
		warm_level = HIGH;
	cold_level = LOW;
	if (cold)
		cold_level = HIGH;
	digitalWrite(lamp_config::warm_led_pin, warm_level);
	digitalWrite(lamp_config::cold_led_pin, cold_level);
}

bool lamp_begin(void)
{
	pinMode(lamp_config::warm_led_pin, OUTPUT);
	pinMode(lamp_config::cold_led_pin, OUTPUT);
	lamp_set_mode(lamp_mode_off);
	return (true);
}

void lamp_set_mode(t_lamp_mode mode)
{
	g_lamp_mode = mode;
	switch (g_lamp_mode)
	{
	case lamp_mode_warm:
		lamp_write_channels(true, false);
		break;
	case lamp_mode_cold:
		lamp_write_channels(false, true);
		break;
	case lamp_mode_mixed:
		lamp_write_channels(true, true);
		break;
	case lamp_mode_off:
	default:
		g_lamp_mode = lamp_mode_off;
		lamp_write_channels(false, false);
		break;
	}
}

t_lamp_mode lamp_get_mode(void)
{
	return (g_lamp_mode);
}

void lamp_set_communication_light(bool illuminated)
{
	lamp_write_channels(illuminated, illuminated);
}
