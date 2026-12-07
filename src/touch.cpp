#include "firmware.h"

#include "config.h"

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
