#include "firmware.h"
#include <time.h>
#include "config.h"

typedef struct s_animation_state
{
	bool active;
	bool illuminated;
	bool restoring;
	bool epoch_timing;
	uint32_t cycle_started_at;
	uint64_t cycle_started_at_epoch;
} t_animation_state;

static t_animation_state g_animation = {};
static bool g_feedback_active = false;
static t_reply_result g_feedback_result = reply_result_sent;
static uint32_t g_feedback_started_at = 0;
static bool g_provisioning_feedback_active = false;
static uint32_t g_provisioning_feedback_started_at = 0;
static bool g_color_running = false;
static uint32_t g_color_started_at = 0;
static uint32_t g_color_duration_ms = 0;
static uint8_t g_color_warm = 0;
static uint8_t g_color_cold = 0;
static uint8_t g_color_from_warm = 0;
static uint8_t g_color_from_cold = 0;
static uint8_t g_color_to_warm = 0;
static uint8_t g_color_to_cold = 0;

static void animation_choose_color(void)
{
	uint32_t brightness;
	uint32_t warmth;

	g_color_from_warm = g_color_warm;
	g_color_from_cold = g_color_cold;
	brightness = 64 + esp_random() % 192;
	warmth = esp_random() % 256;
	g_color_to_warm = brightness * warmth / 255;
	g_color_to_cold = brightness * (255 - warmth) / 255;
	g_color_duration_ms = 2000 + esp_random() % 6001;
	g_color_started_at = millis();
	g_color_running = true;
}

static uint8_t animation_interpolate(
	uint8_t from, uint8_t to, uint32_t elapsed, uint32_t duration)
{
	int32_t difference;

	difference = static_cast<int32_t>(to) - from;
	return (static_cast<uint8_t>(
		from + difference * static_cast<int32_t>(elapsed) /
			static_cast<int32_t>(duration)));
}

static void animation_communication_levels(uint8_t *warm, uint8_t *cold)
{
	uint32_t elapsed;

	if (!animation_is_illuminated())
	{
		g_color_running = false;
		g_color_warm = 0;
		g_color_cold = 0;
		*warm = 0;
		*cold = 0;
		return;
	}
	if (!g_color_running)
		animation_choose_color();
	elapsed = millis() - g_color_started_at;
	if (elapsed >= g_color_duration_ms)
	{
		g_color_warm = g_color_to_warm;
		g_color_cold = g_color_to_cold;
		animation_choose_color();
		elapsed = 0;
	}
	g_color_warm = animation_interpolate(
		g_color_from_warm, g_color_to_warm, elapsed, g_color_duration_ms);
	g_color_cold = animation_interpolate(
		g_color_from_cold, g_color_to_cold, elapsed, g_color_duration_ms);
	*warm = g_color_warm;
	*cold = g_color_cold;
}

static void animation_update_from_elapsed_time(uint32_t elapsed_ms)
{
	uint32_t period;
	uint32_t position;

	period = lamp_config::communication_on_duration_ms * 2 +
		lamp_config::communication_off_duration_ms * 2;
	position = elapsed_ms % period;
	g_animation.illuminated =
		position < lamp_config::communication_on_duration_ms ||
		(position >= lamp_config::communication_on_duration_ms +
					lamp_config::communication_off_duration_ms &&
			position < lamp_config::communication_on_duration_ms * 2 +
					lamp_config::communication_off_duration_ms);
}

void animation_begin(void)
{
	g_feedback_active = false;
	g_provisioning_feedback_active = false;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
	g_animation.active = settings_communication_active();
	g_animation.cycle_started_at = millis();
	g_animation.cycle_started_at_epoch =
		settings_communication_started_at_epoch();
	g_animation.restoring = g_animation.active;
	g_animation.epoch_timing =
		g_animation.active && g_animation.cycle_started_at_epoch != 0;
	g_animation.illuminated = g_animation.active;
}

void animation_start(void)
{
	time_t now;

	g_animation.active = true;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
	g_animation.illuminated = true;
	g_animation.restoring = false;
	g_animation.cycle_started_at = millis();
	now = time(nullptr);
	g_animation.cycle_started_at_epoch = 0;
	if (now >= 1'700'000'000)
		g_animation.cycle_started_at_epoch = now;
	g_animation.epoch_timing = g_animation.cycle_started_at_epoch != 0;
	settings_set_communication_cycle(true, g_animation.cycle_started_at_epoch);
}

void animation_cancel(void)
{
	g_animation.active = false;
	g_animation.illuminated = false;
	g_animation.restoring = false;
	g_animation.epoch_timing = false;
	g_animation.cycle_started_at_epoch = 0;
	settings_set_communication_cycle(false, 0);
}

void animation_update(void)
{
	time_t now;
	uint64_t elapsed_seconds;
	uint32_t position_ms;
	uint32_t elapsed_ms;

	if (g_provisioning_feedback_active &&
		millis() - g_provisioning_feedback_started_at >= 400)
		g_provisioning_feedback_active = false;
	if (g_feedback_active &&
		((g_feedback_result == reply_result_sent &&
				millis() - g_feedback_started_at >= 2000) ||
			(g_feedback_result == reply_result_failed &&
				millis() - g_feedback_started_at >= 1350)))
		g_feedback_active = false;
	if (!g_animation.active)
		return;
	if (g_animation.epoch_timing)
	{
		now = time(nullptr);
		if (now >= 1'700'000'000 &&
			static_cast<uint64_t>(now) >= g_animation.cycle_started_at_epoch)
		{
			elapsed_seconds =
				static_cast<uint64_t>(now) - g_animation.cycle_started_at_epoch;
			if (elapsed_seconds * 1000 >= lamp_config::communication_timeout_ms)
			{
				animation_cancel();
				return;
			}
			position_ms = static_cast<uint32_t>((elapsed_seconds * 1000) %
				(lamp_config::communication_on_duration_ms * 2 +
					lamp_config::communication_off_duration_ms * 2));
			animation_update_from_elapsed_time(position_ms);
			g_animation.restoring = false;
			return;
		}
		if (g_animation.restoring)
		{
			elapsed_ms = millis() - g_animation.cycle_started_at;
			if (elapsed_ms >= lamp_config::communication_timeout_ms)
				animation_cancel();
			else
				animation_update_from_elapsed_time(elapsed_ms);
			return;
		}
	}
	if (g_animation.restoring)
	{
		if (millis() - g_animation.cycle_started_at >=
			lamp_config::communication_timeout_ms)
		{
			animation_cancel();
		}
		return;
	}
	elapsed_ms = millis() - g_animation.cycle_started_at;
	if (elapsed_ms >= lamp_config::communication_timeout_ms)
	{
		animation_cancel();
		return;
	}
	animation_update_from_elapsed_time(elapsed_ms);
}

bool animation_is_active(void)
{
	return (g_animation.active);
}

bool animation_is_illuminated(void)
{
	return (g_animation.active && g_animation.illuminated);
}

void animation_start_feedback(t_reply_result result)
{
	g_feedback_result = result;
	g_feedback_started_at = millis();
	g_feedback_active = true;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
}

void animation_start_provisioning_feedback(void)
{
	g_provisioning_feedback_started_at = millis();
	g_provisioning_feedback_active = true;
}

bool animation_feedback_is_active(void)
{
	return (g_feedback_active || g_provisioning_feedback_active);
}

bool animation_get_levels(uint8_t *warm, uint8_t *cold)
{
	uint32_t phase;

	if (g_provisioning_feedback_active)
	{
		*warm = 0;
		*cold = 0;
		if ((millis() - g_provisioning_feedback_started_at) % 200 < 100)
			*cold = 255;
		return (true);
	}
	if (g_feedback_active)
	{
		*warm = 0;
		*cold = 0;
		if (g_feedback_result == reply_result_sent)
		{
			phase = (millis() - g_feedback_started_at) % 1000;
			if (phase > 500)
				phase = 1000 - phase;
			*warm = static_cast<uint8_t>(phase * 255 / 500);
		}
		else if ((millis() - g_feedback_started_at) % 450 < 300)
			*cold = 255;
		return (true);
	}
	if (!g_animation.active)
		return (false);
	animation_communication_levels(warm, cold);
	return (true);
}
