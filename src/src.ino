#include "firmware.h"

extern "C" bool verifyRollbackLater()
{
	return (true);
}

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

void loop()
{
	application_loop();
}
