/**
 * @file
 * @brief Connects the lamp, touch, network, and sleep parts together.
 */
#include "firmware.h"

static bool g_demo_wifi_stopped = false;
static bool g_demo_cancelled = false;
static bool g_demo_touch_consumed = false;
static uint32_t g_demo_retry_at = 0;
static bool g_demo_retry_waiting = false;

/** @brief Start the lamp parts and restore the saved light mode. */
bool application_begin(void)
{
	bool lamp_ready;
	uint8_t stored_mode;
	t_lamp_mode initial_mode;
	bool touch_ready;
	bool wifi_ready;
	bool telegram_ready;
	bool initialized;

	lamp_ready = lamp_begin();
	animation_begin();
	stored_mode = settings_lamp_mode();
	initial_mode = lamp_mode_off;
	if (stored_mode <= lamp_mode_mixed)
		initial_mode = static_cast<t_lamp_mode>(stored_mode);
	lamp_set_mode(initial_mode);
	touch_ready = touch_begin();
	// Finish the wake touch before network startup can slow down its reading.
	if (touch_ready)
		touch_capture_wake();
	wifi_ready = wifi_begin();
	telegram_ready = telegram_begin();
	ota_begin();
	initialized = lamp_ready && touch_ready && wifi_ready && telegram_ready;
	if (!initialized)
	{
		diagnostics_log(diagnostic_error,
			"application",
			"One or more local components failed to initialize");
	}
	return (initialized);
}

/** @brief Choose what to do with a short, long, or setup touch. */
static void application_handle_touch(t_touch_event event)
{
	static const char *mode_names[] = {"off", "warm", "cold", "mixed"};
	uint8_t next_mode;

	if (event == touch_event_provisioning)
	{
		diagnostics_log(diagnostic_info, "touch", "Provisioning hold detected");
		if (wifi_start_provisioning())
			animation_start_provisioning_feedback();
		return;
	}
	if (event == touch_event_long)
		diagnostics_log(diagnostic_info, "touch", "Long touch detected");
	else
		diagnostics_log(diagnostic_info, "touch", "Short touch detected");
	if (animation_is_active())
	{
		animation_cancel();
		if (event == touch_event_long)
		{
			animation_start_touch_feedback();
			telegram_send_affectionate_message();
		}
		else if (event == touch_event_short)
			telegram_send_animation_acknowledgement();
		return;
	}
	if (event == touch_event_long)
	{
		animation_start_touch_feedback();
		telegram_send_affectionate_message();
		return;
	}
	next_mode = (static_cast<uint8_t>(lamp_get_mode()) + 1) %
		(static_cast<uint8_t>(lamp_mode_mixed) + 1);
	lamp_set_mode(static_cast<t_lamp_mode>(next_mode));
	settings_set_lamp_mode(next_mode);
	diagnostics_log(diagnostic_info,
		"lamp",
		"Mode: %s",
		mode_names[next_mode]);
}

/** @brief Show the animation if there is one, or the normal lamp mode. */
static void application_apply_lamp_state(void)
{
	uint8_t warm;
	uint8_t cold;

	if (animation_get_levels(&warm, &cold))
		lamp_set_animation_levels(warm, cold);
	else
		lamp_set_mode(lamp_get_mode());
}

static void application_update_demo(t_touch_event event)
{
	if (touch_is_pressed() || event != touch_event_none)
	{
		if (!g_demo_cancelled)
			diagnostics_log(diagnostic_info, "application", "Demo stopped");
		g_demo_cancelled = true;
		g_demo_touch_consumed = true;
		if (animation_demo_is_active())
			animation_cancel();
	}
	if (!g_demo_wifi_stopped &&
		(!g_demo_retry_waiting ||
			static_cast<int32_t>(millis() - g_demo_retry_at) >= 0))
	{
		telegram_update(false);
		if (wifi_stop_for_demo())
		{
			g_demo_wifi_stopped = true;
			g_demo_retry_waiting = false;
			power_idle_frequency();
		}
		else
		{
			g_demo_retry_at = millis() + 1000;
			g_demo_retry_waiting = true;
		}
	}
	if (!g_demo_wifi_stopped || !telegram_demo_worker_idle() ||
		!ota_demo_worker_idle())
		return;
	if (g_demo_cancelled)
	{
		ota_demo_finished();
		telegram_demo_finished();
		g_demo_wifi_stopped = false;
		g_demo_cancelled = false;
		g_demo_retry_waiting = false;
		return;
	}
	if (!animation_demo_is_active())
	{
		animation_start_demo();
		diagnostics_log(diagnostic_info, "application", "Demo started offline");
	}
}

/** @brief Give each part of the lamp a turn, then check for sleep. */
void application_loop(void)
{
	t_touch_event event;
	bool network_ready;

	animation_update();
	event = touch_poll();
	if (telegram_demo_requested())
	{
		application_update_demo(event);
		application_apply_lamp_state();
		delay(10);
		return;
	}
	if (g_demo_touch_consumed)
	{
		if (!touch_is_pressed())
			g_demo_touch_consumed = false;
		event = touch_event_none;
	}
	wifi_update();
	if (event != touch_event_none)
		application_handle_touch(event);
	network_ready = wifi_is_connected() && wifi_time_is_synchronized();
	telegram_update(network_ready);
	if (telegram_demo_requested())
		return;
	if (telegram_take_incoming_message())
	{
		animation_start();
		diagnostics_log(diagnostic_info,
			"application",
			"Incoming Telegram message started the light cycle");
	}
	if (telegram_take_ota_request())
		ota_request();
	application_apply_lamp_state();
	ota_update(network_ready,
		animation_is_active() || animation_feedback_is_active() ||
			animation_preview_is_active());
	power_update();
	delay(2);
}
