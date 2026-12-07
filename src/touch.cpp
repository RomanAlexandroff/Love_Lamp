#include "firmware.h"

#include <driver/touch_sensor.h>
#include <esp_sleep.h>
#include "config.h"

RTC_DATA_ATTR static uint32_t g_saved_touch_baseline = 0;
static uint32_t g_touch_baseline = 0;
static uint32_t g_touch_pressed_at = 0;
static uint32_t g_touch_last_poll_at = 0;
static uint32_t g_touch_released_at = 0;
static bool g_touch_pressed = false;
static bool g_touch_initialized = false;

static bool touch_is_active(uint32_t value)
{
	uint32_t threshold;

	threshold = max(lamp_config::touch_threshold_floor,
		static_cast<uint32_t>(
			g_touch_baseline * lamp_config::touch_threshold_ratio));
	return (value > g_touch_baseline + threshold);
}

bool touch_begin(void)
{
	uint64_t total;
	uint32_t i;
	esp_sleep_wakeup_cause_t wakeup;

	wakeup = esp_sleep_get_wakeup_cause();
	if ((wakeup == ESP_SLEEP_WAKEUP_TOUCHPAD ||
			wakeup == ESP_SLEEP_WAKEUP_TIMER) &&
		g_saved_touch_baseline > 0)
	{
		g_touch_baseline = g_saved_touch_baseline;
		touchRead(lamp_config::touch_pin);
		g_touch_initialized = true;
		if (wakeup == ESP_SLEEP_WAKEUP_TOUCHPAD)
		{
			g_touch_pressed = true;
			g_touch_pressed_at = 0;
		}
		return (true);
	}
	total = 0;
	for (i = 0; i < lamp_config::touch_baseline_samples; ++i)
	{
		total += touchRead(lamp_config::touch_pin);
		delay(10);
	}
	g_touch_baseline =
		static_cast<uint32_t>(total / lamp_config::touch_baseline_samples);
	g_touch_initialized = g_touch_baseline > 0;
	if (!g_touch_initialized)
	{
		diagnostics_log(diagnostic_error,
			"touch",
			"Touch sensor returned no usable baseline");
		return (false);
	}

	diagnostics_log(diagnostic_info,
		"touch",
		"Touch baseline sampled; threshold requires hardware calibration");
	return (true);
}

t_touch_event touch_poll(void)
{
	uint32_t value;
	bool touched;
	uint32_t duration;

	if (!g_touch_initialized ||
		millis() - g_touch_last_poll_at < lamp_config::touch_poll_interval_ms)
	{
		return (touch_event_none);
	}

	g_touch_last_poll_at = millis();
	value = touchRead(lamp_config::touch_pin);
	touched = touch_is_active(value);
	if (!g_touch_pressed)
	{
		if (touched &&
			millis() - g_touch_released_at >= lamp_config::touch_debounce_ms)
		{
			g_touch_pressed = true;
			g_touch_pressed_at = millis();
		}
		else if (!touched)
		{
			g_touch_baseline = (g_touch_baseline * 31 + value) / 32;
		}
		return (touch_event_none);
	}

	if (touched)
	{
		return (touch_event_none);
	}

	duration = millis() - g_touch_pressed_at;
	g_touch_pressed = false;
	g_touch_released_at = millis();
	if (duration >= lamp_config::long_touch_duration_ms)
	{
		return (touch_event_long);
	}
	return (touch_event_short);
}

bool touch_is_pressed(void)
{
	return (g_touch_pressed);
}

bool touch_prepare_sleep(void)
{
	touch_pad_t pad;
	int pad_number;
	uint32_t threshold;
	esp_err_t result;

	if (!g_touch_initialized || g_touch_pressed ||
		touch_is_active(touchRead(lamp_config::touch_pin)))
		return (false);
	pad_number = digitalPinToTouchChannel(lamp_config::touch_pin);
	if (pad_number < 0 || pad_number >= TOUCH_PAD_MAX)
	{
		diagnostics_log(diagnostic_error, "touch", "Invalid touch wake pin");
		return (false);
	}
	pad = static_cast<touch_pad_t>(pad_number);
	threshold = max(lamp_config::touch_threshold_floor,
		static_cast<uint32_t>(
			g_touch_baseline * lamp_config::touch_threshold_ratio));
	result = touch_pad_sleep_channel_enable(pad, true);
	if (result == ESP_OK)
		result = touch_pad_sleep_set_threshold(pad, threshold);
	if (result == ESP_OK)
		result = esp_sleep_enable_touchpad_wakeup();
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not configure touch wake: %s",
			esp_err_to_name(result));
		touch_cancel_sleep();
		return (false);
	}
	g_saved_touch_baseline = g_touch_baseline;
	return (true);
}

void touch_cancel_sleep(void)
{
	touch_pad_t pad;
	esp_err_t result;

	pad = static_cast<touch_pad_t>(
		digitalPinToTouchChannel(lamp_config::touch_pin));
	result = touch_pad_sleep_channel_enable(pad, false);
	if (result != ESP_OK)
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not disable touch sleep channel: %s",
			esp_err_to_name(result));
}
