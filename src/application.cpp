#include "firmware.h"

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
	battery_begin();
	animation_begin();
	stored_mode = settings_lamp_mode();
	initial_mode = lamp_mode_off;
	if (stored_mode <= lamp_mode_mixed)
		initial_mode = static_cast<t_lamp_mode>(stored_mode);
	lamp_set_mode(initial_mode);
	touch_ready = touch_begin();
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
			if (!telegram_send_affectionate_message())
				animation_start_feedback(reply_result_failed);
		}
		else if (event == touch_event_short)
			telegram_send_animation_acknowledgement();
		return;
	}
	if (event == touch_event_long)
	{
		if (!telegram_send_affectionate_message())
			animation_start_feedback(reply_result_failed);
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

static void application_apply_lamp_state(void)
{
	uint8_t warm;
	uint8_t cold;

	if (animation_get_levels(&warm, &cold))
		lamp_set_animation_levels(warm, cold);
	else
		lamp_set_mode(lamp_get_mode());
}

void application_loop(void)
{
	t_touch_event event;
	bool network_ready;
	t_reply_result result;

	battery_update();
	wifi_update();
	event = touch_poll();
	if (event != touch_event_none)
		application_handle_touch(event);
	network_ready = wifi_is_connected() && wifi_time_is_synchronized();
	telegram_update(network_ready);
	if (telegram_take_incoming_message())
	{
		animation_start();
		diagnostics_log(diagnostic_info,
			"application",
			"Incoming Telegram message started the light cycle");
	}
	if (telegram_take_ota_request())
		ota_request();
	animation_update();
	if (!animation_feedback_is_active() && telegram_take_reply_result(&result))
		animation_start_feedback(result);
	application_apply_lamp_state();
	ota_update(network_ready,
		animation_is_active() || animation_feedback_is_active());
	power_update();
	delay(2);
}
