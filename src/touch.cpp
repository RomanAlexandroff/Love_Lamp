#include "firmware.h"

#include <driver/touch_sensor.h>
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
static touch_pad_t g_touch_pad;
static t_touch_event g_touch_wake_event = touch_event_none;

static bool touch_read(uint32_t *value)
{
	esp_err_t result;
	bool already_failed;

	already_failed = g_touch_read_failed;
	result = touch_pad_read_raw_data(g_touch_pad, value);
	g_touch_read_failed = result != ESP_OK;
	if (result != ESP_OK)
	{
		if (!already_failed)
			diagnostics_log(diagnostic_error,
				"touch",
				"Could not read touch sensor: %s",
				esp_err_to_name(result));
		return (false);
	}
	return (true);
}

static bool touch_driver_begin(void)
{
	int pad_number;
	esp_err_t result;
	esp_err_t cleanup_result;

	pad_number = digitalPinToTouchChannel(lamp_config::touch_pin);
	if (pad_number < 0 || pad_number >= TOUCH_PAD_MAX)
	{
		diagnostics_log(diagnostic_error, "touch", "Invalid touch pin");
		return (false);
	}
	g_touch_pad = static_cast<touch_pad_t>(pad_number);
	result = touch_pad_init();
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not initialize touch sensor: %s",
			esp_err_to_name(result));
		return (false);
	}
	result = touch_pad_config(g_touch_pad);
	if (result == ESP_OK)
		result = touch_pad_set_fsm_mode(TOUCH_FSM_MODE_TIMER);
	if (result == ESP_OK)
		result = touch_pad_fsm_start();
	if (result != ESP_OK)
	{
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not start touch sensor: %s",
			esp_err_to_name(result));
		cleanup_result = touch_pad_deinit();
		if (cleanup_result != ESP_OK)
			diagnostics_log(diagnostic_error,
				"touch",
				"Could not release touch sensor: %s",
				esp_err_to_name(cleanup_result));
		return (false);
	}
	delay(20);
	return (true);
}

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

static bool touch_is_active(uint32_t value)
{
	return (value > g_touch_baseline + touch_threshold());
}

bool touch_begin(void)
{
	uint64_t total;
	uint32_t i;
	uint32_t value;
	esp_sleep_wakeup_cause_t wakeup;

	if (!touch_driver_begin())
		return (false);
	g_touch_release_pending = false;
	g_touch_wake_event = touch_event_none;
	g_touch_active_observed = false;
	g_touch_sensitivity = settings_touch_sensitivity();
	g_touch_long_duration = settings_long_touch_duration();
	wakeup = esp_sleep_get_wakeup_cause();
	if (settings_touch_baseline(&g_touch_baseline))
	{
		g_touch_initialized = true;
		if (wakeup == ESP_SLEEP_WAKEUP_TOUCHPAD)
		{
			if (!touch_read(&value))
				return (false);
			if (touch_is_active(value))
			{
				g_touch_pressed = true;
				g_touch_pressed_at = millis();
				g_touch_active_observed = true;
				g_touch_last_active_at = g_touch_pressed_at;
			}
			else
				diagnostics_log(diagnostic_warning,
					"touch",
					"Touch wake ignored: sensor not active (raw %lu)",
					static_cast<unsigned long>(value));
		}
		return (true);
	}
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
			"Raw: %lu; baseline: %lu; threshold: %lu; active: %u",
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
	if (millis() - g_touch_release_started_at <
		lamp_config::touch_release_debounce_ms)
		return (touch_event_none);

	duration = g_touch_release_started_at - g_touch_pressed_at;
	g_touch_pressed = false;
	g_touch_release_pending = false;
	g_touch_released_at = g_touch_release_started_at;
	if (g_touch_provisioning_reported)
		return (touch_event_none);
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

bool touch_is_pressed(void)
{
	return (g_touch_pressed);
}

uint32_t touch_get_sensitivity(void)
{
	return (g_touch_sensitivity);
}

bool touch_set_sensitivity(uint32_t sensitivity)
{
	if (sensitivity < lamp_config::touch_sensitivity_min ||
		sensitivity > lamp_config::touch_sensitivity_max)
		return (false);
	g_touch_sensitivity = sensitivity;
	return (true);
}

void touch_set_long_duration(uint32_t duration)
{
	g_touch_long_duration = duration;
}

bool touch_prepare_sleep(void)
{
	uint32_t value;
	uint32_t threshold;
	esp_err_t result;

	if (!g_touch_initialized || g_touch_pressed)
		return (false);
	if (!touch_read(&value) || touch_is_active(value))
		return (false);
	threshold = touch_threshold();
	result = touch_pad_sleep_channel_enable(g_touch_pad, true);
	if (result == ESP_OK)
		result = touch_pad_sleep_set_threshold(g_touch_pad, threshold);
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
	return (true);
}

void touch_cancel_sleep(void)
{
	esp_err_t result;

	result = touch_pad_sleep_channel_enable(g_touch_pad, false);
	if (result != ESP_OK)
		diagnostics_log(diagnostic_error,
			"touch",
			"Could not disable touch sleep channel: %s",
			esp_err_to_name(result));
}

void touch_resume_light_sleep(void)
{
	uint32_t value;

	if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TOUCHPAD)
		return;
	if (!touch_read(&value) || !touch_is_active(value))
	{
		diagnostics_log(diagnostic_warning, "touch",
			"Light-sleep touch wake ignored: sensor not active");
		return;
	}
	g_touch_pressed = true;
	g_touch_pressed_at = millis();
	g_touch_last_active_at = g_touch_pressed_at;
	g_touch_active_observed = true;
	g_touch_release_pending = false;
	g_touch_provisioning_reported = false;
}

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
