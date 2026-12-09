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

typedef struct s_light_pattern
{
	const char *name;
	uint32_t duration_ms;
	uint8_t warm[5];
	uint8_t cold[5];
} t_light_pattern;

static const t_light_pattern g_patterns[] = {
	{"Tlukot srdce", 1200, {0}, {0}},
	{"Něžný dech", 6000, {20, 120, 210, 120, 20}, {5, 25, 45, 25, 5}},
	{"Objetí", 8000, {45, 130, 230, 230, 130}, {20, 55, 85, 85, 55}},
	{"Polibek", 4000, {15, 170, 45, 220, 15}, {5, 35, 10, 55, 5}},
	{"Zamilovaný úsvit", 12000, {20, 65, 130, 200, 245}, {5, 10, 30, 65, 120}},
	{"Večerní něha", 14000, {220, 180, 125, 75, 35}, {100, 65, 35, 15, 5}},
	{"Tanec duší", 9000, {190, 90, 35, 90, 190}, {35, 90, 190, 90, 35}},
	{"Společná cesta", 11000, {50, 110, 180, 110, 50}, {50, 110, 180, 110, 50}},
	{"Jiskra lásky", 5000, {30, 60, 200, 75, 35}, {5, 15, 95, 25, 10}},
	{"Hřejivá vzpomínka", 10000,
		{100, 145, 180, 145, 100}, {12, 25, 40, 25, 12}},
	{"Měsíční pohlazení", 13000,
		{15, 35, 60, 35, 15}, {80, 145, 210, 145, 80}},
	{"Dva světy", 10000, {210, 150, 45, 45, 150}, {45, 45, 150, 210, 150}},
	{"Tiché vyznání", 9000, {25, 50, 105, 165, 105}, {10, 20, 35, 55, 35}},
	{"Vlny něhy", 8000, {60, 165, 220, 165, 60}, {100, 45, 30, 45, 100}},
	{"Stesk", 15000, {35, 80, 145, 80, 35}, {100, 140, 180, 140, 100}},
	{"Touha", 7000, {25, 85, 200, 235, 70}, {0, 10, 35, 65, 10}},
	{"Motýli v břiše", 5500, {30, 145, 65, 185, 55}, {25, 60, 100, 45, 20}},
	{"Pod hvězdami", 12000, {20, 35, 70, 30, 45}, {55, 95, 160, 75, 105}},
	{"Zlatá hodinka", 16000, {160, 195, 230, 195, 160}, {30, 50, 80, 50, 30}},
	{"Dotek na dálku", 7500, {35, 165, 80, 35, 80}, {35, 80, 165, 80, 35}},
	{"Klidné srdce", 10000, {40, 125, 80, 155, 40}, {10, 30, 20, 40, 10}},
	{"Příliv lásky", 14000, {20, 55, 110, 180, 235}, {20, 35, 55, 80, 110}},
	{"Dvě srdce", 6500, {20, 190, 45, 155, 20}, {5, 35, 15, 55, 5}},
	{"Sladký sen", 18000, {50, 90, 145, 100, 60}, {75, 115, 150, 115, 75}},
	{"V objetí světla", 8500, {90, 160, 220, 160, 90}, {90, 130, 180, 130, 90}},
	{"Plamínek", 6000, {135, 175, 150, 205, 160}, {15, 30, 20, 45, 25}},
	{"Jemná vášeň", 9000, {35, 120, 225, 160, 70}, {5, 20, 55, 25, 10}},
	{"Ranní polibek", 10500, {40, 120, 220, 175, 80}, {20, 70, 130, 90, 30}},
	{"Důvěra", 15000, {70, 110, 150, 110, 70}, {70, 110, 150, 110, 70}},
	{"Navždy spolu", 20000, {80, 150, 220, 150, 80}, {140, 90, 55, 90, 140}}
};

static_assert(sizeof(g_patterns) / sizeof(g_patterns[0]) ==
	lamp_config::animation_count, "Animation count mismatch");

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

static uint8_t animation_interpolate(
	uint8_t from, uint8_t to, uint32_t elapsed, uint32_t duration)
{
	int32_t difference;

	difference = static_cast<int32_t>(to) - from;
	return (static_cast<uint8_t>(
		from + difference * static_cast<int32_t>(elapsed) /
			static_cast<int32_t>(duration)));
}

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

static void animation_pattern_levels(
	uint8_t index, uint32_t started_at, uint8_t *warm, uint8_t *cold)
{
	const t_light_pattern *pattern;
	uint32_t phase;
	uint32_t segment;
	uint32_t next;
	uint32_t elapsed;

	pattern = &g_patterns[index];
	phase = ((millis() - started_at) % pattern->duration_ms) * 5;
	segment = phase / pattern->duration_ms;
	next = (segment + 1) % 5;
	elapsed = phase % pattern->duration_ms;
	*warm = animation_interpolate(pattern->warm[segment], pattern->warm[next],
		elapsed, pattern->duration_ms);
	*cold = animation_interpolate(pattern->cold[segment], pattern->cold[next],
		elapsed, pattern->duration_ms);
}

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

void animation_begin(void)
{
	g_feedback_active = false;
	g_provisioning_feedback_active = false;
	g_color_running = false;
	g_color_warm = 0;
	g_color_cold = 0;
	g_preview_active = false;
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
}

void animation_start(void)
{
	time_t now;

	g_animation.active = true;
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
	uint32_t elapsed_ms;

	if (g_provisioning_feedback_active &&
		millis() - g_provisioning_feedback_started_at >= 400)
		g_provisioning_feedback_active = false;
	if (g_feedback_active && millis() - g_feedback_started_at >= 2000)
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
			animation_update_from_elapsed_time(
				static_cast<uint32_t>(elapsed_seconds * 1000));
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

void animation_start_touch_feedback(void)
{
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
	if (!g_animation.active)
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

uint8_t animation_count(void)
{
	return (lamp_config::animation_count);
}

const char *animation_name(uint8_t animation)
{
	if (animation >= lamp_config::animation_count)
		return (nullptr);
	return (g_patterns[animation].name);
}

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

void animation_preview_stop(void)
{
	g_preview_active = false;
	g_color_running = false;
}

bool animation_preview_is_active(void)
{
	return (g_preview_active);
}

bool animation_select(uint8_t animation)
{
	animation_preview_stop();
	if (!settings_set_animation(animation))
		return (false);
	g_selected_animation = animation;
	g_pattern_started_at = millis();
	return (true);
}
