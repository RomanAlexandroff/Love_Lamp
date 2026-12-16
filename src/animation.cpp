/**
 * @file
 * @brief Makes light patterns, previews, and touch feedback.
 */
#include "firmware.h"
#include <esp_rtc_time.h>
#include <esp_sleep.h>
#include <time.h>
#include "config.h"

/** @brief Tracks a message animation and when it started. */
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
static bool g_demo_active = false;
// These values survive deep sleep and help the light cycle keep its place.
RTC_DATA_ATTR static uint64_t g_sleep_saved_at_us = 0;
RTC_DATA_ATTR static uint32_t g_sleep_elapsed_ms = 0;
RTC_DATA_ATTR static bool g_sleep_cycle_saved = false;
static bool g_dark_sleep_wakeup = false;
static bool g_rtc_timing = false;
static uint32_t g_animation_elapsed_ms = 0;
static bool g_feedback_active = false;
static uint32_t g_feedback_started_at = 0;
static bool g_provisioning_feedback_active = false;
static uint32_t g_provisioning_feedback_started_at = 0;
static bool g_color_running = false;
static uint32_t g_color_started_at = 0;
static uint32_t g_color_duration_ms = 0;
static uint32_t g_heartbeat_started_at = 0;
static uint8_t g_color_warm = 0;
static uint8_t g_color_cold = 0;
static uint8_t g_color_from_warm = 0;
static uint8_t g_color_from_cold = 0;
static uint8_t g_color_to_warm = 0;
static uint8_t g_color_to_cold = 0;
static uint8_t g_selected_animation = 0;
static uint8_t g_preview_animation = 0;
static bool g_preview_active = false;
static uint32_t g_pattern_started_at = 0;
static uint32_t g_preview_started_at = 0;

/** @brief Stores a repeating pattern's name, time, and light levels. */
typedef struct s_light_pattern
{
	const char *name;
	uint32_t duration_ms;
	uint8_t warm[5];
	uint8_t cold[5];
} t_light_pattern;

static constexpr uint8_t fireworks_animation_index = 11;
static constexpr uint32_t fireworks_duration_ms = 5000;
static constexpr uint32_t fireworks_tick_ms = 20;

static const t_light_pattern g_patterns[] = {
	{"Tlukot srdce", 1200, {0}, {0}},
	{"Polibek", 4000, {15, 170, 45, 220, 15}, {5, 35, 10, 55, 5}},
	{"Tanec duší", 9000, {190, 90, 35, 90, 190}, {35, 90, 190, 90, 35}},
	{"Jiskra lásky", 5000, {30, 60, 200, 75, 35}, {5, 15, 95, 25, 10}},
	{"Vlny něhy", 8000, {60, 165, 220, 165, 60}, {100, 45, 30, 45, 100}},
	{"Motýli v břiše", 5500, {30, 145, 65, 185, 55}, {25, 60, 100, 45, 20}},
	{"Dotek na dálku", 7500, {35, 165, 80, 35, 80}, {35, 80, 165, 80, 35}},
	{"Klidné srdce", 10000, {40, 125, 80, 155, 40}, {10, 30, 20, 40, 10}},
	{"Příliv lásky", 14000, {20, 55, 110, 180, 235}, {20, 35, 55, 80, 110}},
	{"Dvě srdce", 6500, {20, 190, 45, 155, 20}, {5, 35, 15, 55, 5}},
	{"Navždy spolu", 20000, {80, 150, 220, 150, 80}, {140, 90, 55, 90, 140}},
	{"Ohňostroj!", fireworks_duration_ms, {0}, {0}}
};

/** @brief Stores one point in the fireworks light pattern. */
typedef struct s_light_frame
{
	uint8_t tick;
	uint8_t warm;
	uint8_t cold;
} t_light_frame;

static constexpr t_light_frame g_fireworks[] = {
	{0, 0, 0}, {5, 18, 5}, {9, 255, 175}, {15, 110, 70},
	{20, 50, 35}, {24, 110, 35}, {30, 10, 10}, {42, 0, 0},
	{49, 8, 30}, {53, 110, 255}, {60, 45, 120}, {65, 130, 200},
	{72, 15, 45}, {82, 0, 0}, {94, 30, 15}, {100, 255, 230},
	{106, 120, 80}, {111, 30, 100}, {115, 190, 230}, {121, 30, 50},
	{130, 160, 100}, {136, 30, 20}, {150, 0, 0}, {170, 20, 40},
	{174, 180, 255}, {180, 80, 110}, {184, 155, 180}, {192, 25, 30},
	{200, 0, 0}, {212, 40, 15}, {216, 255, 150}, {223, 80, 55},
	{228, 140, 90}, {236, 15, 10}, {250, 0, 0}
};

static_assert(sizeof(g_patterns) / sizeof(g_patterns[0]) ==
	lamp_config::animation_count, "Animation count mismatch");
static_assert(g_fireworks[sizeof(g_fireworks) / sizeof(g_fireworks[0]) - 1].tick *
	fireworks_tick_ms == fireworks_duration_ms, "Fireworks duration mismatch");

/** @brief Pick the next heartbeat color and how slowly to fade to it. */
static void animation_choose_color(void)
{
	uint32_t warmth;

	g_color_from_warm = g_color_warm;
	g_color_from_cold = g_color_cold;
	warmth = esp_random() % 256;
	g_color_to_warm = warmth;
	g_color_to_cold = 255 - warmth;
	g_color_duration_ms = 2000 + esp_random() % 6001;
	g_color_started_at = millis();
	g_color_running = true;
}

/** @brief Find a value partway between two light levels. */
static uint8_t animation_interpolate(
	uint8_t from, uint8_t to, uint32_t elapsed, uint32_t duration)
{
	int32_t difference;

	difference = static_cast<int32_t>(to) - from;
	return (static_cast<uint8_t>(
		from + difference * static_cast<int32_t>(elapsed) /
			static_cast<int32_t>(duration)));
}

/** @brief Find the warm and cold levels for the fireworks pattern. */
static void animation_fireworks_levels(
	uint32_t started_at, uint8_t *warm, uint8_t *cold)
{
	uint32_t phase;
	uint32_t start;
	uint32_t duration;
	size_t index;

	phase = (millis() - started_at) % fireworks_duration_ms;
	index = 0;
	while (phase >=
		static_cast<uint32_t>(g_fireworks[index + 1].tick) * fireworks_tick_ms)
		++index;
	start = static_cast<uint32_t>(g_fireworks[index].tick) * fireworks_tick_ms;
	duration = static_cast<uint32_t>(
		g_fireworks[index + 1].tick - g_fireworks[index].tick) *
		fireworks_tick_ms;
	*warm = animation_interpolate(
		g_fireworks[index].warm, g_fireworks[index + 1].warm,
		phase - start, duration);
	*cold = animation_interpolate(
		g_fireworks[index].cold, g_fireworks[index + 1].cold,
		phase - start, duration);
}

/** @brief Find the brightness of the current heartbeat pulse. */
static uint8_t animation_heartbeat_level(void)
{
	uint32_t phase;

	phase = (millis() - g_heartbeat_started_at) % 1200;
	if (phase < 120)
		return (phase * 255 / 120);
	if (phase < 280)
		return (255 - (phase - 120) * 215 / 160);
	if (phase < 400)
		return (40 + (phase - 280) * 180 / 120);
	if (phase < 650)
		return (220 - (phase - 400) * 220 / 250);
	return (0);
}

/** @brief Mix heartbeat pulses with slowly changing warm and cold colors. */
static void animation_heartbeat_levels(
	bool illuminated, uint8_t *warm, uint8_t *cold)
{
	uint32_t elapsed;
	uint32_t heartbeat;

	if (!illuminated)
	{
		g_color_running = false;
		g_color_warm = 0;
		g_color_cold = 0;
		*warm = 0;
		*cold = 0;
		return;
	}
	if (!g_color_running)
	{
		animation_choose_color();
		g_color_warm = g_color_to_warm;
		g_color_cold = g_color_to_cold;
		g_color_from_warm = g_color_warm;
		g_color_from_cold = g_color_cold;
		g_heartbeat_started_at = millis();
	}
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
	heartbeat = animation_heartbeat_level();
	*warm = g_color_warm * heartbeat / 255;
	*cold = g_color_cold * heartbeat / 255;
}

/** @brief Find the current light levels for a selected pattern. */
static void animation_pattern_levels(
	uint8_t index, uint32_t started_at, uint8_t *warm, uint8_t *cold)
{
	const t_light_pattern *pattern;
	uint32_t phase;
	uint32_t segment;
	uint32_t next;
	uint32_t elapsed;

	if (index == fireworks_animation_index)
	{
		animation_fireworks_levels(started_at, warm, cold);
		return;
	}
	pattern = &g_patterns[index];
	// Fade between five light levels, then wrap back to the first one.
	phase = ((millis() - started_at) % pattern->duration_ms) * 5;
	segment = phase / pattern->duration_ms;
	next = (segment + 1) % 5;
	elapsed = phase % pattern->duration_ms;
	*warm = animation_interpolate(pattern->warm[segment], pattern->warm[next],
		elapsed, pattern->duration_ms);
	*cold = animation_interpolate(pattern->cold[segment], pattern->cold[next],
		elapsed, pattern->duration_ms);
}

/** @brief Decide whether the message animation should be lit or dark. */
static void animation_update_from_elapsed_time(uint32_t elapsed_ms)
{
	uint32_t period;
	uint32_t position;

	if (elapsed_ms < lamp_config::communication_initial_on_duration_ms)
	{
		g_animation.illuminated = true;
		return;
	}
	period = lamp_config::communication_off_duration_ms +
		lamp_config::communication_on_duration_ms;
	position = (elapsed_ms -
		lamp_config::communication_initial_on_duration_ms) % period;
	g_animation.illuminated =
		position >= lamp_config::communication_off_duration_ms;
}

/** @brief Load the selected pattern and restore any saved message cycle. */
void animation_begin(void)
{
	esp_sleep_wakeup_cause_t wakeup;

	g_feedback_active = false;
	g_provisioning_feedback_active = false;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
	g_preview_active = false;
	g_demo_active = false;
	g_selected_animation = settings_animation();
	g_pattern_started_at = millis();
	g_animation.active = settings_communication_active();
	g_animation.cycle_started_at = millis();
	g_animation.cycle_started_at_epoch =
		settings_communication_started_at_epoch();
	g_animation.restoring = g_animation.active;
	g_animation.epoch_timing =
		g_animation.active && g_animation.cycle_started_at_epoch != 0;
	g_animation.illuminated = g_animation.active;
	wakeup = esp_sleep_get_wakeup_cause();
	g_dark_sleep_wakeup = g_animation.active && g_sleep_cycle_saved &&
		(wakeup == ESP_SLEEP_WAKEUP_TIMER ||
			wakeup == ESP_SLEEP_WAKEUP_TOUCHPAD) &&
		esp_rtc_get_time_us() >= g_sleep_saved_at_us;
	g_rtc_timing = g_dark_sleep_wakeup;
	g_animation_elapsed_ms = 0;
	if (g_rtc_timing)
		animation_update();
}

/** @brief Start a new message animation and save its start time. */
void animation_start(void)
{
	time_t now;

	g_demo_active = false;
	g_animation.active = true;
	g_sleep_cycle_saved = false;
	g_rtc_timing = false;
	g_animation_elapsed_ms = 0;
	g_pattern_started_at = millis();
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

void animation_start_demo(void)
{
	animation_cancel();
	g_preview_active = false;
	g_feedback_active = false;
	g_provisioning_feedback_active = false;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
	g_pattern_started_at = millis();
	g_demo_active = true;
}

/** @brief Stop the message animation and forget its saved cycle. */
void animation_cancel(void)
{
	g_animation.active = false;
	g_demo_active = false;
	g_sleep_cycle_saved = false;
	g_rtc_timing = false;
	g_animation.illuminated = false;
	g_animation.restoring = false;
	g_animation.epoch_timing = false;
	g_animation.cycle_started_at_epoch = 0;
	settings_set_communication_cycle(false, 0);
}

/** @brief Update feedback and message timing, even after sleep or restart. */
void animation_update(void)
{
	time_t now;
	uint64_t elapsed_seconds;
	uint32_t elapsed_ms;

	if (g_provisioning_feedback_active &&
		millis() - g_provisioning_feedback_started_at >= 400)
		g_provisioning_feedback_active = false;
	if (g_feedback_active && millis() - g_feedback_started_at >= 2000)
		g_feedback_active = false;
	if (!g_animation.active)
		return;
	// Use the sleep clock when the usual running clock has restarted.
	if (g_rtc_timing)
	{
		elapsed_seconds =
			(esp_rtc_get_time_us() - g_sleep_saved_at_us) / 1000;
		elapsed_seconds += g_sleep_elapsed_ms;
		if (elapsed_seconds >= lamp_config::communication_timeout_ms)
		{
			animation_cancel();
			return;
		}
		g_animation_elapsed_ms = static_cast<uint32_t>(elapsed_seconds);
		animation_update_from_elapsed_time(g_animation_elapsed_ms);
		g_animation.restoring = false;
		return;
	}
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
			g_animation_elapsed_ms =
				static_cast<uint32_t>(elapsed_seconds * 1000);
			animation_update_from_elapsed_time(g_animation_elapsed_ms);
			g_animation.restoring = false;
			return;
		}
		if (g_animation.restoring)
		{
			elapsed_ms = millis() - g_animation.cycle_started_at;
			g_animation_elapsed_ms = elapsed_ms;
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
	g_animation_elapsed_ms = elapsed_ms;
	if (elapsed_ms >= lamp_config::communication_timeout_ms)
	{
		animation_cancel();
		return;
	}
	animation_update_from_elapsed_time(elapsed_ms);
}

/** @brief Say whether a message animation is running. */
bool animation_is_active(void)
{
	return (g_animation.active || g_demo_active);
}

/** @brief Say whether the message animation is in its lit phase. */
bool animation_is_illuminated(void)
{
	return (g_demo_active || (g_animation.active && g_animation.illuminated));
}

bool animation_demo_is_active(void)
{
	return (g_demo_active);
}

/** @brief Say whether this boot woke from an animation's dark sleep. */
bool animation_dark_sleep_wakeup(void)
{
	return (g_dark_sleep_wakeup);
}

/** @brief Return the time left in the dark phase, or zero if it is lit. */
uint32_t animation_dark_sleep_remaining_ms(void)
{
	uint32_t period;
	uint32_t position;

	if (!g_animation.active || g_animation.illuminated)
		return (0);
	period = lamp_config::communication_off_duration_ms +
		lamp_config::communication_on_duration_ms;
	position = (g_animation_elapsed_ms -
		lamp_config::communication_initial_on_duration_ms) % period;
	period = lamp_config::communication_off_duration_ms - position;
	if (period > lamp_config::communication_timeout_ms - g_animation_elapsed_ms)
		period = lamp_config::communication_timeout_ms - g_animation_elapsed_ms;
	return (period);
}

/** @brief Save the cycle's timing so it can continue after deep sleep. */
void animation_prepare_dark_sleep(void)
{
	g_sleep_elapsed_ms = g_animation_elapsed_ms;
	g_sleep_saved_at_us = esp_rtc_get_time_us();
	g_sleep_cycle_saved = true;
}

/** @brief Start the warm pulses that confirm a long touch. */
void animation_start_touch_feedback(void)
{
	g_feedback_started_at = millis();
	g_feedback_active = true;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
}

/** @brief Start the cold flashes that confirm the setup portal opened. */
void animation_start_provisioning_feedback(void)
{
	g_provisioning_feedback_started_at = millis();
	g_provisioning_feedback_active = true;
}

/** @brief Say whether touch or setup feedback is still playing. */
bool animation_feedback_is_active(void)
{
	return (g_feedback_active || g_provisioning_feedback_active);
}

/**
 * @brief Give the current animation's light levels to the caller.
 * @return True if an animation or feedback should replace normal lighting.
 */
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
		phase = (millis() - g_feedback_started_at) % 1000;
		if (phase > 500)
			phase = 1000 - phase;
		*warm = static_cast<uint8_t>(phase * 255 / 500);
		return (true);
	}
	if (g_preview_active)
	{
		if (g_preview_animation == 0)
			animation_heartbeat_levels(true, warm, cold);
		else
			animation_pattern_levels(
				g_preview_animation, g_preview_started_at, warm, cold);
		return (true);
	}
	if (!animation_is_active())
		return (false);
	if (g_selected_animation == 0)
		animation_heartbeat_levels(animation_is_illuminated(), warm, cold);
	else if (!animation_is_illuminated())
	{
		*warm = 0;
		*cold = 0;
	}
	else
		animation_pattern_levels(
			g_selected_animation, g_pattern_started_at, warm, cold);
	return (true);
}

/** @brief Return the number of patterns available in setup. */
uint8_t animation_count(void)
{
	return (lamp_config::animation_count);
}

/** @brief Return a pattern's name, or null if its number is not valid. */
const char *animation_name(uint8_t animation)
{
	if (animation >= lamp_config::animation_count)
		return (nullptr);
	return (g_patterns[animation].name);
}

/** @brief Start a temporary preview without saving the selection. */
bool animation_preview_start(uint8_t animation)
{
	if (animation >= lamp_config::animation_count)
		return (false);
	g_preview_animation = animation;
	g_preview_started_at = millis();
	g_color_running = false;
	g_preview_active = true;
	return (true);
}

/** @brief Stop the temporary pattern preview. */
void animation_preview_stop(void)
{
	g_preview_active = false;
	g_color_running = false;
}

/** @brief Say whether a temporary preview is playing. */
bool animation_preview_is_active(void)
{
	return (g_preview_active);
}

/** @brief Save the pattern to use for future message animations. */
bool animation_select(uint8_t animation)
{
	animation_preview_stop();
	if (!settings_set_animation(animation))
		return (false);
	g_selected_animation = animation;
	g_pattern_started_at = millis();
	return (true);
}
