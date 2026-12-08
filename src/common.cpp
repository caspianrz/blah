#include <noon/app.h>
#include <noon/common.h>

#include <stdio.h> // for vsnprintf

using namespace Noon;

void Log::info(const char *format, ...) {
	char	msg[max_length];
	va_list ap;
	va_start(ap, format);
	vsnprintf(msg, sizeof(char) * max_length, format, ap);
	va_end(ap);

#ifndef NOON_OFFLINE_ASSETS
	if (App::is_running() && App::config().on_log) {
		App::config().on_log(msg, Category::Info);
	} else
#endif
	{
		printf("%s\n", msg);
	}
}

void Log::warn(const char *format, ...) {
	char	msg[max_length];
	va_list ap;
	va_start(ap, format);
	vsnprintf(msg, sizeof(char) * max_length, format, ap);
	va_end(ap);

#ifndef NOON_OFFLINE_ASSETS
	if (App::is_running() && App::config().on_log) {
		App::config().on_log(msg, Category::Warning);
	} else
#endif
	{
		printf("WARN: %s\n", msg);
	}
}

void Log::error(const char *format, ...) {
	char	msg[max_length];
	va_list ap;
	va_start(ap, format);
	vsnprintf(msg, sizeof(char) * max_length, format, ap);
	va_end(ap);

#ifndef NOON_OFFLINE_ASSETS
	if (App::is_running() && App::config().on_log) {
		App::config().on_log(msg, Category::Error);
	} else
#endif
	{
		printf("ERROR: %s\n", msg);
	}
}

