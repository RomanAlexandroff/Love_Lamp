/**
 * @file
 * @brief Reads the touch pad and turns touches into lamp actions.
 */
#include "firmware.h"

#include <esp32-hal-touch-ng.h>
#include <esp_sleep.h>
#include "config.h"

static uint32_t g_touch_baseline = 0;
static uint32_t g_touch_sensitivity = lamp_config::touch_sensitivity_default;
static uint32_t g_touch_long_duration = lamp_config::long_touch_duration_ms;
static uint32_t g_touch_pressed_at = 0;
static uint32_t g_touch_last_poll_at = 0;
static uint32_t g_touch_released_at = 0;
static uint32_t g_touch_release_started_at = 0;
static uint32_t g_touch_debug_logged_at = 0;
static uint32_t g_touch_last_active_at = 0;
static bool g_touch_pressed = false;
static bool g_touch_release_pending = false;
static bool g_touch_provisioning_reported = false;
static bool g_touch_initialized = false;
static bool g_touch_active_observed = false;
static bool g_touch_read_failed = false;
static t_touch_event g_touch_wake_event = touch_event_none;

/** @brief Read the smoothed touch value; report a failed read once. */
static bool touch_read(uint32_t *value)
{
	bool already_failed;

	already_failed = g_touch_read_failed;
	*value = touchRead(lamp_config::touch_pin);
	g_touch_read_failed = *value == 0;
	if (g_touch_read_failed)
	{
		if (!already_failed)
			diagnostics_log(diagnostic_error,
				"touch",
				"Could not read touch sensor");
		return (false);
	}
	return (true);
}

/** @brief Start the touch sensor and check that its pin works. */
static bool touch_driver_begin(void)
{
	int pad_number;
	uint32_t value;

	pad_number = digitalPinToTouchChannel(lamp_config::touch_pin);
	if (pad_number < 0)
	{
		diagnostics_log(diagnostic_error, "touch", "Invalid touch pin");
		return (false);
	}
	value = touchRead(lamp_config::touch_pin);
	if (value == 0)
	{
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not initialize touch sensor");
		return (false);
	}
	delay(20);
	return (true);
}

/** @brief Find how far a reading must rise to count as a touch. */
static uint32_t touch_threshold(void)
{
	uint32_t threshold;

	threshold = max(lamp_config::touch_threshold_floor,
		static_cast<uint32_t>(
			g_touch_baseline * lamp_config::touch_threshold_ratio));
	threshold = static_cast<uint32_t>(
		static_cast<uint64_t>(threshold) *
		lamp_config::touch_sensitivity_default / g_touch_sensitivity);
	if (threshold == 0)
		threshold = 1;
	return (threshold);
}

/** @brief Check a reading against the saved untouched level. */
static bool touch_is_active(uint32_t value)
{
	return (value > g_touch_baseline + touch_threshold());
}

/** @brief Start tracking a touch that woke the lamp. */
static void touch_begin_wake(uint32_t value)
{
	g_touch_pressed = true;
	g_touch_pressed_at = millis();
	g_touch_last_active_at = g_touch_pressed_at;
	g_touch_active_observed = touch_is_active(value);
	g_touch_release_pending = false;
	g_touch_provisioning_reported = false;
	if (!g_touch_active_observed)
		diagnostics_log(diagnostic_info,
			"touch",
			"Touch wake: sensor inactive, reading %lu, baseline %lu, "
			"threshold %lu",
			static_cast<unsigned long>(value),
			static_cast<unsigned long>(g_touch_baseline),
			static_cast<unsigned long>(touch_threshold()));
}

/** @brief Start touch sensing and load or measure the untouched level. */
bool touch_begin(void)
{
	uint64_t total;
	uint32_t i;
	uint32_t value;
	esp_sleep_wakeup_cause_t wakeup;

	wakeup = esp_sleep_get_wakeup_cause();
	if (!touch_driver_begin())
		return (false);
	g_touch_release_pending = false;
	g_touch_wake_event = touch_event_none;
	g_touch_active_observed = false;
	g_touch_sensitivity = settings_touch_sensitivity();
	g_touch_long_duration = settings_long_touch_duration();
	if (settings_touch_baseline(&g_touch_baseline))
	{
		g_touch_initialized = true;
		if (wakeup == ESP_SLEEP_WAKEUP_TOUCHPAD)
		{
			// The finger may already be gone, but the wake was still a touch.
			if (!touch_read(&value))
				return (false);
			touch_begin_wake(value);
		}
		return (true);
	}
	// Measure the untouched pad once; later starts use the saved baseline.
	total = 0;
	for (i = 0; i < lamp_config::touch_baseline_samples; ++i)
	{
		if (!touch_read(&value))
			return (false);
		total += value;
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
	if (!settings_set_touch_baseline(g_touch_baseline))
	{
		g_touch_initialized = false;
		return (false);
	}

	diagnostics_log(diagnostic_info,
		"touch",
		"Baseline: %lu; activation threshold: %lu (requires calibration)",
		static_cast<unsigned long>(g_touch_baseline),
		static_cast<unsigned long>(g_touch_baseline + touch_threshold()));
	return (true);
}

/**
 * @brief Read the pad and report a short, long, or setup touch.
 *
 * A release must stay quiet for a little while to avoid false releases.
 */
t_touch_event touch_poll(void)
{
	uint32_t value;
	bool touched;
	uint32_t duration;
	uint32_t observed_duration;
	t_touch_event wake_event;

	if (g_touch_wake_event != touch_event_none)
	{
		wake_event = g_touch_wake_event;
		g_touch_wake_event = touch_event_none;
		return (wake_event);
	}
	if (!g_touch_initialized ||
		millis() - g_touch_last_poll_at < lamp_config::touch_poll_interval_ms)
	{
		return (touch_event_none);
	}

	g_touch_last_poll_at = millis();
	if (!touch_read(&value))
		return (touch_event_none);
	touched = touch_is_active(value);
	if (lamp_config::touch_debug_logging &&
		millis() - g_touch_debug_logged_at >=
			lamp_config::touch_debug_interval_ms)
	{
		g_touch_debug_logged_at = millis();
		diagnostics_log(diagnostic_info,
			"touch",
			"Reading: %lu; baseline: %lu; threshold: %lu; active: %u",
			static_cast<unsigned long>(value),
			static_cast<unsigned long>(g_touch_baseline),
			static_cast<unsigned long>(g_touch_baseline + touch_threshold()),
			static_cast<unsigned int>(touched));
	}
	if (!g_touch_pressed)
	{
		if (touched &&
			millis() - g_touch_released_at >= lamp_config::touch_debounce_ms)
		{
			diagnostics_log(diagnostic_info,
				"touch",
				"Touch activation: reading %lu, baseline %lu, delta %lu, "
				"threshold %lu",
				static_cast<unsigned long>(value),
				static_cast<unsigned long>(g_touch_baseline),
				static_cast<unsigned long>(value - g_touch_baseline),
				static_cast<unsigned long>(touch_threshold()));
			g_touch_pressed = true;
			g_touch_pressed_at = millis();
			g_touch_last_active_at = g_touch_pressed_at;
			g_touch_active_observed = true;
			g_touch_release_pending = false;
			g_touch_provisioning_reported = false;
		}
		return (touch_event_none);
	}

	if (touched)
	{
		g_touch_last_active_at = millis();
		g_touch_active_observed = true;
		g_touch_release_pending = false;
		if (!g_touch_provisioning_reported &&
			millis() - g_touch_pressed_at >=
				lamp_config::provisioning_touch_duration_ms)
		{
			g_touch_provisioning_reported = true;
			return (touch_event_provisioning);
		}
		return (touch_event_none);
	}

	if (!g_touch_release_pending)
	{
		g_touch_release_started_at = millis();
		g_touch_release_pending = true;
		return (touch_event_none);
	}
	// Wait for a steady release so a noisy reading does not end the touch.
	if (millis() - g_touch_release_started_at <
		lamp_config::touch_release_debounce_ms)
		return (touch_event_none);

	duration = g_touch_release_started_at - g_touch_pressed_at;
	g_touch_pressed = false;
	g_touch_release_pending = false;
	g_touch_released_at = g_touch_release_started_at;
	if (g_touch_provisioning_reported)
		return (touch_event_none);
	// A gap in readings is not proof that the finger was still down.
	observed_duration = 0;
	if (g_touch_active_observed)
		observed_duration = g_touch_last_active_at - g_touch_pressed_at;
	if ((duration >= g_touch_long_duration &&
			observed_duration < g_touch_long_duration) ||
		(duration >= lamp_config::provisioning_touch_duration_ms &&
			observed_duration <
				lamp_config::provisioning_touch_duration_ms))
	{
		diagnostics_log(diagnostic_warning, "touch",
			"Touch duration uncertain; using observed hold");
		duration = observed_duration;
	}
	if (duration >= lamp_config::provisioning_touch_duration_ms)
		return (touch_event_provisioning);
	if (duration >= g_touch_long_duration)
	{
		return (touch_event_long);
	}
	return (touch_event_short);
}

/** @brief Say whether a touch is still being tracked. */
bool touch_is_pressed(void)
{
	return (g_touch_pressed);
}

/** @brief Return the current touch sensitivity as a percentage. */
uint32_t touch_get_sensitivity(void)
{
	return (g_touch_sensitivity);
}

/** @brief Change touch sensitivity in memory if it is in range. */
bool touch_set_sensitivity(uint32_t sensitivity)
{
	if (sensitivity < lamp_config::touch_sensitivity_min ||
		sensitivity > lamp_config::touch_sensitivity_max)
		return (false);
	g_touch_sensitivity = sensitivity;
	return (true);
}

/** @brief Set the long-touch time in milliseconds. */
void touch_set_long_duration(uint32_t duration)
{
	g_touch_long_duration = duration;
}

/** @brief Ask the touch sensor to wake the lamp when it is touched. */
bool touch_prepare_sleep(void)
{
	uint32_t value;
	uint32_t threshold;

	if (!g_touch_initialized || g_touch_pressed)
		return (false);
	if (!touch_read(&value) || touch_is_active(value))
		return (false);
	threshold = touch_threshold();
	touchSleepWakeUpEnable(lamp_config::touch_pin, threshold);
	diagnostics_log(diagnostic_info,
		"touch",
		"Requested touch sleep wake threshold %lu",
		static_cast<unsigned long>(threshold));
	return (true);
}

/** @brief Turn off the touch wake source after a sleep attempt. */
void touch_cancel_sleep(void)
{
	esp_err_t result;

	result = esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TOUCHPAD);
	if (result != ESP_OK)
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not disable touch wake: %s",
			esp_err_to_name(result));
}

/** @brief Start tracking a touch that ended light sleep. */
void touch_resume_light_sleep(void)
{
	uint32_t value;

	if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TOUCHPAD)
		return;
	if (!touch_read(&value))
		return;
	touch_begin_wake(value);
}

/**
 * @brief Track a wake touch before slow startup or network work begins.
 *
 * Keep the resulting event for the main loop to handle.
 */
void touch_capture_wake(void)
{
	uint32_t started_at;
	t_touch_event event;

	started_at = millis();
	while (g_touch_pressed)
	{
		event = touch_poll();
		if (event != touch_event_none)
		{
			g_touch_wake_event = event;
			return;
		}
		if (g_touch_read_failed && millis() - started_at >
			lamp_config::provisioning_touch_duration_ms +
				lamp_config::touch_release_debounce_ms + 1000)
		{
			diagnostics_log(diagnostic_error, "touch",
				"Could not finish wake touch");
			g_touch_pressed = false;
			g_touch_release_pending = false;
			return;
		}
		delay(lamp_config::touch_poll_interval_ms);
	}
}
