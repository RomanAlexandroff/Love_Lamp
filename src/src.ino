/**
 * @file
 * @brief Arduino starts the lamp here and repeatedly runs its main loop.
 */
#include "firmware.h"

/** @brief Let the lamp check a new update before accepting it. */
extern "C" bool verifyRollbackLater()
{
	return (true);
}

/** @brief Start saved settings and the lamp, then check the new firmware. */
void setup()
{
	bool configuration_ready;
	bool application_ready;

	Serial.begin(115200);
	delay(100);

	configuration_ready = settings_begin();
	power_handle_brownout();
	application_ready = application_begin();
	if (!configuration_ready)
	{
		diagnostics_log(diagnostic_error,
			"startup",
			"Persistent configuration is unavailable");
	}
	firmware_health_validate(configuration_ready && application_ready);
}

/** @brief Run the lamp's main loop again. */
void loop()
{
	application_loop();
}
