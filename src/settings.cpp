#include "firmware.h"
#include <Preferences.h>

namespace
{
	constexpr char namespace_name[] = "affection";
	constexpr char ssid_key[] = "ssid";
	constexpr char password_key[] = "wifi_pw";
	constexpr char token_key[] = "tg_token";
	constexpr char chat_key[] = "tg_chat";
	constexpr char provisioning_alphabet[] =
		"ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
	constexpr size_t provisioning_alphabet_length =
		sizeof(provisioning_alphabet) - 1;

	Preferences g_preferences;
	bool g_settings_ready = false;

	String settings_optional_string(const char *key)
	{
		if (!g_settings_ready || !g_preferences.isKey(key))
			return ("");
		return (g_preferences.getString(key, ""));
	}
} // namespace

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

String settings_wifi_ssid(void)
{
	return (settings_optional_string(ssid_key));
}

String settings_wifi_password(void)
{
	return (settings_optional_string(password_key));
}

String settings_telegram_token(void)
{
	return (settings_optional_string(token_key));
}

String settings_telegram_chat_id(void)
{
	return (settings_optional_string(chat_key));
}

uint32_t settings_last_telegram_update_id(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUInt("tg_offset", 0));
}

void settings_set_last_telegram_update_id(uint32_t update_id)
{
	if (g_settings_ready && g_preferences.putUInt("tg_offset", update_id) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Telegram update offset");
	}
}

bool settings_telegram_updates_initialized(void)
{
	return (g_settings_ready && g_preferences.getBool("tg_init", false));
}

void settings_set_telegram_updates_initialized(bool initialized)
{
	if (g_settings_ready && g_preferences.putBool("tg_init", initialized) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Telegram initialization state");
	}
}

uint8_t settings_wifi_association_failures(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUChar("wifi_fails", 0));
}

void settings_set_wifi_association_failures(uint8_t failures)
{
	if (g_settings_ready && g_preferences.putUChar("wifi_fails", failures) == 0)
	{
		diagnostics_log(diagnostic_error,
			"configuration",
			"Could not persist Wi-Fi association count");
	}
}

bool settings_provisioning_eligible(void)
{
	return (g_settings_ready && g_preferences.getBool("provision", false));
}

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

String settings_pending_reply(void)
{
	return (settings_optional_string("tg_reply"));
}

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

void settings_clear_pending_reply(void)
{
	if (g_settings_ready)
		g_preferences.remove("tg_reply");
}

uint32_t settings_pending_acknowledgements(void)
{
	if (!g_settings_ready || !g_preferences.isKey("tg_ack"))
		return (0);
	return (g_preferences.getUInt("tg_ack", 0));
}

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

bool settings_communication_active(void)
{
	return (g_settings_ready && g_preferences.getBool("comm_active", false));
}

uint64_t settings_communication_started_at_epoch(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getULong64("comm_start", 0));
}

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

uint8_t settings_lamp_mode(void)
{
	if (!g_settings_ready)
		return (0);
	return (g_preferences.getUChar("lamp_mode", 0));
}

void settings_set_lamp_mode(uint8_t mode)
{
	if (g_settings_ready && g_preferences.putUChar("lamp_mode", mode) == 0)
	{
		diagnostics_log(
			diagnostic_error, "configuration", "Could not persist lamp mode");
	}
}

bool settings_save_network(const char *ssid,
	const char *password,
	const char *bot_token,
	const char *chat_id)
{
	if (!g_settings_ready || ssid == nullptr || password == nullptr ||
		bot_token == nullptr || chat_id == nullptr || ssid[0] == '\0' ||
		bot_token[0] == '\0' || chat_id[0] == '\0')
	{
		return (false);
	}

	return (g_preferences.putString(ssid_key, ssid) > 0 &&
		g_preferences.putString(password_key, password) > 0 &&
		g_preferences.putString(token_key, bot_token) > 0 &&
		g_preferences.putString(chat_key, chat_id) > 0);
}

bool settings_has_wifi_credentials(void)
{
	return (!settings_wifi_ssid().isEmpty());
}

bool settings_has_telegram_credentials(void)
{
	return (!settings_telegram_token().isEmpty() &&
		!settings_telegram_chat_id().isEmpty());
}
