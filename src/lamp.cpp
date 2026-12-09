#include "firmware.h"
#include "config.h"

static t_lamp_mode g_lamp_mode = lamp_mode_off;
static uint8_t g_brightness = 100;
static uint16_t g_warm_level = 256;
static uint16_t g_cold_level = 256;

static bool lamp_write_levels(uint8_t warm, uint8_t cold)
{
	bool success;

	warm = (static_cast<uint32_t>(warm) * g_brightness + 50) / 100;
	cold = (static_cast<uint32_t>(cold) * g_brightness + 50) / 100;
	success = true;
	if (g_warm_level != warm)
	{
		if (!ledcWrite(lamp_config::warm_led_pin, warm))
		{
			diagnostics_log(diagnostic_error, "lamp", "Warm PWM write failed");
			success = false;
		}
		else
			g_warm_level = warm;
	}
	if (g_cold_level != cold)
	{
		if (!ledcWrite(lamp_config::cold_led_pin, cold))
		{
			diagnostics_log(diagnostic_error, "lamp", "Cold PWM write failed");
			success = false;
		}
		else
			g_cold_level = cold;
	}
	return (success);
}

bool lamp_begin(void)
{
	if (!ledcAttach(lamp_config::warm_led_pin,
			lamp_config::led_pwm_frequency_hz,
			lamp_config::led_pwm_resolution_bits))
	{
		diagnostics_log(diagnostic_error, "lamp", "Warm PWM setup failed");
		return (false);
	}
	if (!ledcAttach(lamp_config::cold_led_pin,
			lamp_config::led_pwm_frequency_hz,
			lamp_config::led_pwm_resolution_bits))
	{
		diagnostics_log(diagnostic_error, "lamp", "Cold PWM setup failed");
		if (!ledcDetach(lamp_config::warm_led_pin))
			diagnostics_log(diagnostic_error, "lamp", "PWM cleanup failed");
		return (false);
	}
	g_lamp_mode = lamp_mode_off;
	g_brightness = settings_brightness();
	return (lamp_write_levels(0, 0));
}

void lamp_set_mode(t_lamp_mode mode)
{
	g_lamp_mode = mode;
	switch (g_lamp_mode)
	{
	case lamp_mode_warm:
		lamp_write_levels(255, 0);
		break;
	case lamp_mode_cold:
		lamp_write_levels(0, 255);
		break;
	case lamp_mode_mixed:
		lamp_write_levels(255, 255);
		break;
	case lamp_mode_off:
	default:
		g_lamp_mode = lamp_mode_off;
		lamp_write_levels(0, 0);
		break;
	}
}

t_lamp_mode lamp_get_mode(void)
{
	return (g_lamp_mode);
}

uint8_t lamp_get_brightness(void)
{
	return (g_brightness);
}

bool lamp_set_brightness(uint8_t percent)
{
	if (!settings_set_brightness(percent))
		return (false);
	g_brightness = percent;
	return (true);
}

void lamp_set_animation_levels(uint8_t warm, uint8_t cold)
{
	lamp_write_levels(warm, cold);
}
