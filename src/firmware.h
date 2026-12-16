/**
 * @file
 * @brief Shared names and functions used by the lamp's firmware parts.
 */
#ifndef FIRMWARE_H
#define FIRMWARE_H

#include <Arduino.h>

/** @brief The kinds of messages shown in the Serial monitor. */
typedef enum e_diagnostic_level
{
	diagnostic_info,
	diagnostic_warning,
	diagnostic_error
} t_diagnostic_level;

/** @brief The lamp's normal light modes. */
typedef enum e_lamp_mode
{
	lamp_mode_off,
	lamp_mode_warm,
	lamp_mode_cold,
	lamp_mode_mixed
} t_lamp_mode;

/** @brief The actions a touch can report to the main loop. */
typedef enum e_touch_event
{
	touch_event_none,
	touch_event_short,
	touch_event_long,
	touch_event_provisioning
} t_touch_event;

/** @brief Print a message to the Serial monitor. */
void diagnostics_log(
	t_diagnostic_level level, const char *component, const char *format, ...);

/** @name Saved settings and queued messages
 * These values are kept in the chip's storage between restarts.
 * @{
 */
bool settings_begin(void);
String settings_wifi_ssid(void);
String settings_wifi_password(void);
String settings_telegram_token(void);
String settings_telegram_chat_id(void);
uint32_t settings_last_telegram_update_id(void);
void settings_set_last_telegram_update_id(uint32_t update_id);
bool settings_telegram_updates_initialized(void);
void settings_set_telegram_updates_initialized(bool initialized);
uint8_t settings_wifi_association_failures(void);
void settings_set_wifi_association_failures(uint8_t failures);
bool settings_provisioning_eligible(void);
void settings_set_provisioning_eligible(bool eligible);
String settings_pending_reply(void);
bool settings_append_pending_reply(const char *reply);
void settings_clear_pending_reply(void);
uint32_t settings_pending_acknowledgements(void);
bool settings_add_acknowledgement(void);
bool settings_remove_acknowledgement(void);
String settings_provisioning_password(void);
bool settings_communication_active(void);
uint64_t settings_communication_started_at_epoch(void);
void settings_set_communication_cycle(bool active, uint64_t started_at_epoch);
uint8_t settings_lamp_mode(void);
void settings_set_lamp_mode(uint8_t mode);
uint8_t settings_brightness(void);
bool settings_set_brightness(uint8_t percent);
bool settings_touch_baseline(uint32_t *baseline);
bool settings_set_touch_baseline(uint32_t baseline);
uint32_t settings_touch_sensitivity(void);
bool settings_set_touch_sensitivity(uint32_t sensitivity);
uint32_t settings_long_touch_duration(void);
bool settings_set_long_touch_duration(uint32_t duration);
uint8_t settings_animation(void);
bool settings_set_animation(uint8_t animation);
bool settings_save_network(const char *ssid,
	const char *password,
	const char *bot_token,
	const char *chat_id);
bool settings_has_wifi_credentials(void);
bool settings_has_telegram_credentials(void);

/** @} */

/** @name Light outputs
 * The lamp has separate warm and cold light channels.
 * @{
 */
bool lamp_begin(void);
void lamp_set_mode(t_lamp_mode mode);
t_lamp_mode lamp_get_mode(void);
uint8_t lamp_get_brightness(void);
bool lamp_set_brightness(uint8_t percent);
void lamp_set_animation_levels(uint8_t warm, uint8_t cold);
bool lamp_prepare_lit_deep_sleep(void);
bool lamp_hold_dark_for_sleep(void);
void lamp_cancel_lit_deep_sleep(void);
bool lamp_lit_deep_sleep_wakeup(void);

/** @} */

/** @name Animations and feedback
 * These functions choose light levels for messages, previews, and feedback.
 * @{
 */
void animation_begin(void);
void animation_start(void);
void animation_start_demo(void);
void animation_cancel(void);
void animation_update(void);
bool animation_is_active(void);
bool animation_is_illuminated(void);
bool animation_demo_is_active(void);
void animation_start_touch_feedback(void);
void animation_start_provisioning_feedback(void);
bool animation_feedback_is_active(void);
bool animation_get_levels(uint8_t *warm, uint8_t *cold);
uint8_t animation_count(void);
const char *animation_name(uint8_t animation);
bool animation_preview_start(uint8_t animation);
void animation_preview_stop(void);
bool animation_preview_is_active(void);
bool animation_select(uint8_t animation);
bool animation_dark_sleep_wakeup(void);
uint32_t animation_dark_sleep_remaining_ms(void);
void animation_prepare_dark_sleep(void);

/** @} */

/** @name Touch sensor
 * These functions turn sensor readings into touch events.
 * @{
 */
bool touch_begin(void);
t_touch_event touch_poll(void);
bool touch_prepare_sleep(void);
void touch_cancel_sleep(void);
void touch_resume_light_sleep(void);
void touch_capture_wake(void);
bool touch_is_pressed(void);
uint32_t touch_get_sensitivity(void);
bool touch_set_sensitivity(uint32_t sensitivity);
void touch_set_long_duration(uint32_t duration);

/** @} */

/** @name Wi-Fi and setup
 * The setup portal runs on the lamp's own temporary Wi-Fi network.
 * @{
 */
bool wifi_begin(void);
void wifi_update(void);
bool wifi_start_provisioning(void);
bool wifi_is_connected(void);
bool wifi_time_is_synchronized(void);
bool wifi_provisioning_is_active(void);
bool wifi_stop_for_sleep(void);
bool wifi_stop_for_demo(void);
void wifi_defer_after_light_sleep(void);

/** @} */

/** @name Telegram
 * A separate worker handles network requests and queued messages.
 * @{
 */
bool telegram_begin(void);
void telegram_update(bool network_ready);
bool telegram_take_incoming_message(void);
bool telegram_take_ota_request(void);
bool telegram_demo_requested(void);
bool telegram_demo_worker_idle(void);
void telegram_demo_finished(void);
bool telegram_send_affectionate_message(void);
bool telegram_send_animation_acknowledgement(void);
bool telegram_send_status(const char *text);
bool telegram_prepare_sleep(bool require_poll);
void telegram_cancel_sleep(void);
uint64_t telegram_sleep_interval_us(void);
bool telegram_network_needed(void);

/** @} */

/** @name Firmware updates
 * OTA means a firmware update downloaded over Wi-Fi.
 * @{
 */
void ota_begin(void);
void ota_request(void);
void ota_update(bool network_ready, bool application_busy);
bool ota_sleep_ready(void);
bool ota_dark_sleep_ready(void);
void ota_prepare_dark_sleep(void);
bool ota_network_needed(void);
bool ota_request_demo(void);
bool ota_demo_worker_idle(void);
void ota_demo_finished(void);

/** @} */

/** @name Power and startup
 * @{
 */
void power_update(void);
bool power_deep_sleep_wakeup(void);
void power_handle_brownout(void);
bool power_network_frequency(void);
void power_idle_frequency(void);

void firmware_health_validate(bool local_initialization_succeeded);
bool application_begin(void);
void application_loop(void);

/** @} */
#endif
