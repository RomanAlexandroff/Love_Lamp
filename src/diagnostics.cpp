/**
 * @file
 * @brief Prints short messages to the Serial monitor.
 */
#include "firmware.h"
#include <stdarg.h>
#include <stdio.h>

/** @brief Print a message with its level and the part that sent it. */
void diagnostics_log(
	t_diagnostic_level level, const char *component, const char *format, ...)
{
	const char *label;
	char message[256];
	va_list arguments;

	label = "INFO";
	if (level == diagnostic_warning)
		label = "WARN";
	else if (level == diagnostic_error)
		label = "ERROR";
	va_start(arguments, format);
	vsnprintf(message, sizeof(message), format, arguments);
	va_end(arguments);
	Serial.printf("[%s] %s: %s\n", label, component, message);
}
