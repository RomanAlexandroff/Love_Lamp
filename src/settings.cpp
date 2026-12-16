/**
 * @file
 * @brief Keeps settings and queued messages in the chip's saved storage.
 */
#include "firmware.h"
#include <Preferences.h>
#include "config.h"

namespace
{
	constexpr char namespace_name[] = "affection";
	constexpr char ssid_key[] = "ssid";
	constexpr char password_key[] = "wifi_pw";
	constexpr char token_key[] = "tg_token";
	constexpr char chat_key[] = "tg_chat";
	constexpr char animation_key[] = "animation_v3";
	constexpr uint8_t removed_animation = 255;
	// Translate old saved pattern numbers; 255 means the pattern was removed.
	constexpr uint8_t legacy_animations[] = {
		0, 255, 255, 1, 255, 255, 2, 255, 3, 255,
		255, 255, 255, 4, 255, 255, 5, 255, 255, 6,
		7, 8, 9, 255, 255, 255, 255, 255, 255, 10
	};
	constexpr char provisioning_alphabet[] =
		"ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
	constexpr size_t provisioning_alphabet_length =
		sizeof(provisioning_alphabet) - 1;

	Preferences g_preferences;
	bool g_settings_ready = false;

	/** @brief Read a saved string, or return an empty string if missing. */
	String settings_optional_string(const char *key)
	{
		if (!g_settings_ready || !g_preferences.isKey(key))
			return ("");
		return (g_preferences.getString(key, ""));
	}

	/** @brief Save a filled field; leave the old value if it is blank. */
	bool settings_save_filled_string(const char *key, const char *value)
	{
		if (value[0] == '\0')
			return (true);
		if (g_preferences.putString(key, value) > 0)
			return (true);
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist setting: %s",
			key);
		return (false);
	}
} // namespace

/** @brief Open the lamp's saved settings. */
bool settings_begin(void)
{
	g_settings_ready = g_preferences.begin(namespace_name, false);
	if (!g_settings_ready)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not open NVS namespace");
	}
	return (g_settings_ready);
}

/** @brief Read the saved Wi-Fi network name. */
String settings_wifi_ssid(void)
{
	return (settings_optional_string(ssid_key));
}

/** @brief Read the saved Wi-Fi password. */
String settings_wifi_password(void)
{
	return (settings_optional_string(password_key));
}

/** @brief Read the saved Telegram bot token. */
String settings_telegram_token(void)
{
	return (settings_optional_string(token_key));
}

/** @brief Read the chat ID allowed to talk to the lamp. */
String settings_telegram_chat_id(void)
{
	return (settings_optional_string(chat_key));
}

/** @brief Read the next Telegram update ID to ask for. */
uint32_t settings_last_telegram_update_id(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUInt("tg_offset", 0));
}

/** @brief Save the next Telegram update ID so old messages are not repeated. */
void settings_set_last_telegram_update_id(uint32_t update_id)
{
	if (g_settings_ready && g_preferences.putUInt("tg_offset", update_id) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Telegram update offset");
	}
}

/** @brief Say whether the first Telegram update check has finished. */
bool settings_telegram_updates_initialized(void)
{
	return (g_settings_ready && g_preferences.getBool("tg_init", false));
}

/** @brief Save whether the first Telegram update check has finished. */
void settings_set_telegram_updates_initialized(bool initialized)
{
	if (g_settings_ready && g_preferences.putBool("tg_init", initialized) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Telegram initialization state");
	}
}

/** @brief Read the saved count of Wi-Fi connection failures. */
uint8_t settings_wifi_association_failures(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUChar("wifi_fails", 0));
}

/** @brief Save the count of Wi-Fi connection failures. */
void settings_set_wifi_association_failures(uint8_t failures)
{
	if (g_settings_ready && g_preferences.putUChar("wifi_fails", failures) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Wi-Fi association count");
	}
}

/** @brief Read the saved setup eligibility flag. */
bool settings_provisioning_eligible(void)
{
	return (g_settings_ready && g_preferences.getBool("provision", false));
}

/** @brief Save the setup eligibility flag if it changed. */
void settings_set_provisioning_eligible(bool eligible)
{
	if (!g_settings_ready ||
		g_preferences.getBool("provision", false) == eligible)
	{
		return;
	}
	if (g_preferences.putBool("provision", eligible) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist provisioning eligibility");
	}
}

/** @brief Read the saved affectionate messages waiting to be sent. */
String settings_pending_reply(void)
{
	return (settings_optional_string("tg_reply"));
}

/** @brief Add a message to the saved queue if there is enough room. */
bool settings_append_pending_reply(const char *reply)
{
	String queued;

	if (!g_settings_ready || reply == nullptr || reply[0] == '\0')
		return (false);
	queued = settings_optional_string("tg_reply");
	if (!queued.isEmpty())
		queued += '\n';
	queued += reply;
	if (queued.length() > 512)
		return (false);
	return (g_preferences.putString("tg_reply", queued) > 0);
}

/** @brief Remove the saved affectionate message queue. */
void settings_clear_pending_reply(void)
{
	if (g_settings_ready)
		g_preferences.remove("tg_reply");
}

/** @brief Count saved acknowledgements still waiting to be sent. */
uint32_t settings_pending_acknowledgements(void)
{
	if (!g_settings_ready || !g_preferences.isKey("tg_ack"))
		return (0);
	return (g_preferences.getUInt("tg_ack", 0));
}

/** @brief Save one more acknowledgement to send later. */
bool settings_add_acknowledgement(void)
{
	uint32_t count;

	if (!g_settings_ready)
		return (false);
	count = settings_pending_acknowledgements();
	if (count == UINT32_MAX)
		return (false);
	return (g_preferences.putUInt("tg_ack", count + 1) > 0);
}

/** @brief Remove one acknowledgement after it has been sent. */
bool settings_remove_acknowledgement(void)
{
	uint32_t count;

	if (!g_settings_ready)
		return (false);
	count = settings_pending_acknowledgements();
	if (count == 0)
		return (false);
	return (g_preferences.putUInt("tg_ack", count - 1) > 0);
}

/** @brief Read or create a saved setup password. */
String settings_provisioning_password(void)
{
	String password;
	size_t i;

	if (!g_settings_ready)
		return ("");
	password = settings_optional_string("ap_password");
	if (password.length() >= 8)
		return (password);
	password.reserve(12);
	for (i = 0; i < 12; ++i)
	{
		password +=
			provisioning_alphabet[esp_random() % provisioning_alphabet_length];
	}
	if (g_preferences.putString("ap_password", password) == 0)
		return ("");
	return (password);
}

/** @brief Say whether a message animation was saved as active. */
bool settings_communication_active(void)
{
	return (g_settings_ready && g_preferences.getBool("comm_active", false));
}

/** @brief Read the saved message animation start time in Unix seconds. */
uint64_t settings_communication_started_at_epoch(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getULong64("comm_start", 0));
}

/** @brief Save whether the message animation is running and when it began. */
void settings_set_communication_cycle(bool active, uint64_t started_at_epoch)
{
	uint64_t saved_started_at;

	if (!g_settings_ready)
		return;
	saved_started_at = started_at_epoch;
	if (!active)
		saved_started_at = 0;
	if (g_preferences.putBool("comm_active", active) == 0 ||
		g_preferences.putULong64("comm_start", saved_started_at) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist communication-cycle state");
	}
}

/** @brief Read the saved normal light mode. */
uint8_t settings_lamp_mode(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUChar("lamp_mode", 0));
}

/** @brief Save the normal light mode. */
void settings_set_lamp_mode(uint8_t mode)
{
	if (g_settings_ready && g_preferences.putUChar("lamp_mode", mode) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not persist lamp mode");
	}
}

/** @brief Read brightness as a percentage, using 100 if it is missing. */
uint8_t settings_brightness(void)
{
	uint8_t percent;

	if (!g_settings_ready || !g_preferences.isKey("brightness"))
		return (100);
	percent = g_preferences.getUChar("brightness", 100);
	if (percent > 100)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Invalid saved brightness");
		return (100);
	}
	return (percent);
}

/** @brief Save a valid brightness percentage. */
bool settings_set_brightness(uint8_t percent)
{
	if (!g_settings_ready || percent > 100)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Cannot save brightness");
		return (false);
	}
	if (g_preferences.putUChar("brightness", percent) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not persist brightness");
		return (false);
	}
	return (true);
}

/** @brief Read the saved untouched sensor level into baseline. */
bool settings_touch_baseline(uint32_t *baseline)
{
	if (!g_settings_ready || baseline == nullptr ||
		!g_preferences.isKey("touch_base"))
		return (false);
	*baseline = g_preferences.getUInt("touch_base", 0);
	if (*baseline == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Invalid touch baseline");
		return (false);
	}
	return (true);
}

/** @brief Save the first valid untouched sensor level. */
bool settings_set_touch_baseline(uint32_t baseline)
{
	if (!g_settings_ready || baseline == 0 ||
		g_preferences.isKey("touch_base") ||
		g_preferences.putUInt("touch_base", baseline) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not save touch baseline");
		return (false);
	}
	return (true);
}

/** @brief Read touch sensitivity, or use the default if it is invalid. */
uint32_t settings_touch_sensitivity(void)
{
	uint32_t value;

	value = lamp_config::touch_sensitivity_default;
	if (g_settings_ready && g_preferences.isKey("touch_sens"))
		value = g_preferences.getUInt("touch_sens", value);
	if (value < lamp_config::touch_sensitivity_min ||
		value > lamp_config::touch_sensitivity_max)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Invalid touch sensitivity");
		return (lamp_config::touch_sensitivity_default);
	}
	return (value);
}

/** @brief Save touch sensitivity if it is in range. */
bool settings_set_touch_sensitivity(uint32_t sensitivity)
{
	if (!g_settings_ready || sensitivity < lamp_config::touch_sensitivity_min ||
		sensitivity > lamp_config::touch_sensitivity_max ||
		g_preferences.putUInt("touch_sens", sensitivity) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not save touch sensitivity");
		return (false);
	}
	return (true);
}

/** @brief Read the long-touch time in milliseconds, or use the default. */
uint32_t settings_long_touch_duration(void)
{
	uint32_t value;

	value = lamp_config::long_touch_duration_ms;
	if (g_settings_ready && g_preferences.isKey("touch_long"))
		value = g_preferences.getUInt("touch_long", value);
	if (value < lamp_config::long_touch_min_ms ||
		value >= lamp_config::provisioning_touch_duration_ms)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Invalid long touch duration");
		return (lamp_config::long_touch_duration_ms);
	}
	return (value);
}

/** @brief Save a valid long-touch time in milliseconds. */
bool settings_set_long_touch_duration(uint32_t duration)
{
	if (!g_settings_ready || duration < lamp_config::long_touch_min_ms ||
		duration >= lamp_config::provisioning_touch_duration_ms ||
		g_preferences.putUInt("touch_long", duration) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not save touch duration");
		return (false);
	}
	return (true);
}

/** @brief Read the selected animation, including older saved selections. */
uint8_t settings_animation(void)
{
	uint8_t value;

	if (!g_settings_ready)
		return (0);
	if (g_preferences.isKey(animation_key))
		value = g_preferences.getUChar(animation_key, 0);
	else if (g_preferences.isKey("animation_v2"))
	{
		value = g_preferences.getUChar("animation_v2", 0);
		// The removed song was 11; fireworks moved from 12 to 11.
		if (value == 11)
			value = removed_animation;
		else if (value == 12)
			value = 11;
	}
	else if (g_preferences.isKey("animation"))
	{
		value = g_preferences.getUChar("animation", 0);
		if (value < sizeof(legacy_animations))
			value = legacy_animations[value];
		else
			value = removed_animation;
	}
	else
		return (0);
	if (value >= lamp_config::animation_count)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Invalid saved animation");
		return (0);
	}
	return (value);
}

/** @brief Save a valid animation selection. */
bool settings_set_animation(uint8_t animation)
{
	if (!g_settings_ready || animation >= lamp_config::animation_count ||
		g_preferences.putUChar(animation_key, animation) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not save animation");
		return (false);
	}
	return (true);
}

/** @brief Save filled network fields; blank fields keep their old values. */
bool settings_save_network(const char *ssid,
	const char *password,
	const char *bot_token,
	const char *chat_id)
{
	if (!g_settings_ready || ssid == nullptr || password == nullptr ||
		bot_token == nullptr || chat_id == nullptr)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Cannot save network settings");
		return (false);
	}
	return (settings_save_filled_string(ssid_key, ssid) &&
		settings_save_filled_string(password_key, password) &&
		settings_save_filled_string(token_key, bot_token) &&
		settings_save_filled_string(chat_key, chat_id));
}

/** @brief Say whether a Wi-Fi network name is saved. */
bool settings_has_wifi_credentials(void)
{
	return (!settings_wifi_ssid().isEmpty());
}

/** @brief Say whether both Telegram settings are saved. */
bool settings_has_telegram_credentials(void)
{
	return (!settings_telegram_token().isEmpty() &&
		!settings_telegram_chat_id().isEmpty());
}
