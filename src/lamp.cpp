/**
 * @file
 * @brief Controls the warm and cold lights and their brightness.
 */
#include "firmware.h"
#include <driver/ledc.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include "config.h"

static t_lamp_mode g_lamp_mode = lamp_mode_off;
static uint8_t g_brightness = 100;
static uint16_t g_warm_level = 256;
static uint16_t g_cold_level = 256;
RTC_DATA_ATTR static bool g_lit_sleep_held = false;
static bool g_lit_sleep_wakeup = false;

/** @brief Set one light channel, where 0 is off and 255 is fully on. */
static bool lamp_write_channel(ledc_channel_t channel, uint8_t level)
{
	uint32_t duty;
	esp_err_t result;

	duty = level;
	// With 8-bit PWM, duty 256 keeps the light fully on.
	if (level == 255)
		duty = 256;
	result = ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, duty);
	if (result == ESP_OK)
		result = ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error, "lamp", "PWM write failed: %s",
			esp_err_to_name(result));
		return (false);
	}
	return (true);
}

/** @brief Scale both light levels by the saved brightness and show them. */
static bool lamp_write_levels(uint8_t warm, uint8_t cold)
{
	bool success;

	warm = (static_cast<uint32_t>(warm) * g_brightness + 50) / 100;
	cold = (static_cast<uint32_t>(cold) * g_brightness + 50) / 100;
	success = true;
	if (g_warm_level != warm)
	{
		if (!lamp_write_channel(LEDC_CHANNEL_0, warm))
		{
			diagnostics_log(diagnostic_error, "lamp", "Warm PWM write failed");
			success = false;
		}
		else
			g_warm_level = warm;
	}
	if (g_cold_level != cold)
	{
		if (!lamp_write_channel(LEDC_CHANNEL_1, cold))
		{
			diagnostics_log(diagnostic_error, "lamp", "Cold PWM write failed");
			success = false;
		}
		else
			g_cold_level = cold;
	}
	return (success);
}

/** @brief Set the light channels for the selected normal mode. */
static bool lamp_apply_mode(t_lamp_mode mode)
{
	g_lamp_mode = mode;
	switch (g_lamp_mode)
	{
	case lamp_mode_warm:
		return (lamp_write_levels(255, 0));
	case lamp_mode_cold:
		return (lamp_write_levels(0, 255));
	case lamp_mode_mixed:
		return (lamp_write_levels(255, 255));
	case lamp_mode_off:
	default:
		g_lamp_mode = lamp_mode_off;
		return (lamp_write_levels(0, 0));
	}
}

/** @brief Set up both lights and restore their state after lit deep sleep. */
bool lamp_begin(void)
{
	ledc_timer_config_t timer;
	ledc_channel_config_t channel;
	esp_err_t result;
	uint8_t stored_mode;
	bool levels_ready;

	g_lit_sleep_wakeup = g_lit_sleep_held &&
		(esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER ||
			esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TOUCHPAD);
	if (g_lit_sleep_held)
	{
		// Return held pins to normal GPIO before setting up PWM again.
		result =
			rtc_gpio_deinit(static_cast<gpio_num_t>(lamp_config::warm_led_pin));
		if (result == ESP_OK)
			result = rtc_gpio_deinit(
				static_cast<gpio_num_t>(lamp_config::cold_led_pin));
		if (result != ESP_OK)
		{
			diagnostics_log(diagnostic_error, "lamp",
				"Could not restore GPIO: %s", esp_err_to_name(result));
			lamp_cancel_lit_deep_sleep();
			return (false);
		}
	}
	timer = {};
	timer.speed_mode = LEDC_LOW_SPEED_MODE;
	timer.timer_num = LEDC_TIMER_0;
	timer.duty_resolution =
		static_cast<ledc_timer_bit_t>(lamp_config::led_pwm_resolution_bits);
	timer.freq_hz = lamp_config::led_pwm_frequency_hz;
	timer.clk_cfg = LEDC_USE_RC_FAST_CLK;
	result = ledc_timer_config(&timer);
	channel = {};
	channel.speed_mode = LEDC_LOW_SPEED_MODE;
	channel.timer_sel = LEDC_TIMER_0;
	channel.intr_type = LEDC_INTR_DISABLE;
	channel.sleep_mode = LEDC_SLEEP_MODE_KEEP_ALIVE;
	channel.channel = LEDC_CHANNEL_0;
	channel.gpio_num = lamp_config::warm_led_pin;
	if (result == ESP_OK)
		result = ledc_channel_config(&channel);
	channel.channel = LEDC_CHANNEL_1;
	channel.gpio_num = lamp_config::cold_led_pin;
	if (result == ESP_OK)
		result = ledc_channel_config(&channel);
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error, "lamp", "PWM setup failed: %s",
			esp_err_to_name(result));
		lamp_cancel_lit_deep_sleep();
		return (false);
	}
	g_lamp_mode = lamp_mode_off;
	g_brightness = settings_brightness();
	g_warm_level = 256;
	g_cold_level = 256;
	stored_mode = lamp_mode_off;
	if (g_lit_sleep_wakeup)
	{
		stored_mode = settings_lamp_mode();
		if (stored_mode > lamp_mode_mixed)
			stored_mode = lamp_mode_off;
	}
	levels_ready = lamp_apply_mode(static_cast<t_lamp_mode>(stored_mode));
	lamp_cancel_lit_deep_sleep();
	return (levels_ready && !g_lit_sleep_held);
}

/** @brief Keep one light pin on or off while the chip is in deep sleep. */
static bool lamp_hold_pin(uint8_t pin, bool on)
{
	gpio_num_t gpio;
	esp_err_t result;

	gpio = static_cast<gpio_num_t>(pin);
	result = rtc_gpio_init(gpio);
	if (result == ESP_OK)
		result = rtc_gpio_set_direction(gpio, RTC_GPIO_MODE_OUTPUT_ONLY);
	if (result == ESP_OK)
		result = rtc_gpio_set_level(gpio, on);
	if (result == ESP_OK)
		result = rtc_gpio_hold_en(gpio);
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error, "lamp", "RTC output failed: %s",
			esp_err_to_name(result));
		return (false);
	}
	return (true);
}

/** @brief Hold the current fully bright light mode during deep sleep. */
bool lamp_prepare_lit_deep_sleep(void)
{
	t_lamp_mode mode;

	mode = g_lamp_mode;
	g_lit_sleep_held = true;
	if (!lamp_hold_pin(lamp_config::warm_led_pin,
			g_lamp_mode == lamp_mode_warm || g_lamp_mode == lamp_mode_mixed) ||
		!lamp_hold_pin(lamp_config::cold_led_pin,
			g_lamp_mode == lamp_mode_cold || g_lamp_mode == lamp_mode_mixed))
	{
		lamp_cancel_lit_deep_sleep();
		if (!lamp_begin())
			diagnostics_log(diagnostic_error, "lamp", "PWM restore failed");
		lamp_set_mode(mode);
		return (false);
	}
	return (true);
}

/** @brief Keep both lights off during deep sleep. */
bool lamp_hold_dark_for_sleep(void)
{
	rtc_gpio_hold_dis(static_cast<gpio_num_t>(lamp_config::warm_led_pin));
	rtc_gpio_hold_dis(static_cast<gpio_num_t>(lamp_config::cold_led_pin));
	g_lit_sleep_held = true;
	if (lamp_hold_pin(lamp_config::warm_led_pin, false) &&
		lamp_hold_pin(lamp_config::cold_led_pin, false))
		return (true);
	lamp_cancel_lit_deep_sleep();
	return (false);
}

/** @brief Release the held light pins after sleep or a failed setup. */
void lamp_cancel_lit_deep_sleep(void)
{
	esp_err_t warm_result;
	esp_err_t cold_result;

	if (!g_lit_sleep_held)
		return;
	warm_result =
		rtc_gpio_hold_dis(static_cast<gpio_num_t>(lamp_config::warm_led_pin));
	cold_result =
		rtc_gpio_hold_dis(static_cast<gpio_num_t>(lamp_config::cold_led_pin));
	if (warm_result != ESP_OK || cold_result != ESP_OK)
		diagnostics_log(diagnostic_error, "lamp", "Could not release RTC hold");
	else
		g_lit_sleep_held = false;
}

/** @brief Say whether the lamp woke with its light outputs held during sleep. */
bool lamp_lit_deep_sleep_wakeup(void)
{
	return (g_lit_sleep_wakeup);
}

/** @brief Change the normal light mode. */
void lamp_set_mode(t_lamp_mode mode)
{
	lamp_apply_mode(mode);
}

/** @brief Return the current normal light mode. */
t_lamp_mode lamp_get_mode(void)
{
	return (g_lamp_mode);
}

/** @brief Return the saved brightness as a percentage. */
uint8_t lamp_get_brightness(void)
{
	return (g_brightness);
}

/** @brief Save a new brightness and use it for later light updates. */
bool lamp_set_brightness(uint8_t percent)
{
	if (!settings_set_brightness(percent))
		return (false);
	g_brightness = percent;
	return (true);
}

/** @brief Show the warm and cold levels chosen by an animation. */
void lamp_set_animation_levels(uint8_t warm, uint8_t cold)
{
	lamp_write_levels(warm, cold);
}
