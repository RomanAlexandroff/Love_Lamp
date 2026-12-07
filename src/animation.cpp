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
