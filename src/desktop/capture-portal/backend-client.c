/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <systemd/sd-bus.h>
#include <stdio.h>
#include <string.h>
#define DEST "org.freedesktop.impl.portal.desktop.tamlinux"
#define DESK "/org/freedesktop/portal/desktop"
#define SHOT "org.freedesktop.impl.portal.Screenshot"
#define CAST "org.freedesktop.impl.portal.ScreenCast"
#define REQUEST "/org/freedesktop/portal/desktop/request/test/request"
#define SESSION "/org/freedesktop/portal/desktop/session/test/session"

int main(void)
{
	sd_bus *bus = NULL;
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message *result = NULL;
	uint32_t code = 999;
	if (sd_bus_open_user(&bus) < 0)
		return 1;
	int status = sd_bus_call_method(bus, DEST, DESK, SHOT, "Screenshot",
		&error, &result, "ossa{sv}", REQUEST, "org.example.Test", "", 0);
	if (status >= 0 || !sd_bus_error_has_name(&error, SD_BUS_ERROR_ACCESS_DENIED))
		goto fail;
	sd_bus_error_free(&error);
	if (sd_bus_request_name(bus, "org.freedesktop.portal.Desktop", 0) < 0)
		goto fail;
	if (sd_bus_call_method(bus, DEST, DESK, SHOT, "Screenshot",
	    &error, &result, "ossa{sv}", REQUEST, "org.example.Test", "", 0) < 0 ||
	    sd_bus_message_read(result, "u", &code) < 0 || code != 0)
		goto fail;
	puts("Screenshot returned successfully");
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, DESK, "org.freedesktop.impl.portal.Settings", "ReadAll",
	    &error, &result, "as", 0) < 0)
		goto fail;
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, DESK, "org.freedesktop.impl.portal.FileChooser", "OpenFile",
	    &error, &result, "osssa{sv}", REQUEST, "org.example.Test", "", "Open", 2,
	    "multiple", "b", 1, "filters", "a(sa(us))", 1, "Text", 1, 0U, "*.txt") < 0)
		goto fail;
	const char *key, *first, *second;
	if (sd_bus_message_read(result, "u", &code) <= 0 || code != 0 ||
	    sd_bus_message_enter_container(result, 'a', "{sv}") <= 0 ||
	    sd_bus_message_read(result, "{sv}", &key, "as", 2, &first, &second) <= 0 ||
	    strcmp(key, "uris") || strcmp(first, "file:///tmp/a%20b.txt") || strcmp(second, "file:///tmp/c.txt"))
		goto fail;
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, DESK, "org.freedesktop.impl.portal.FileChooser", "SaveFile",
	    &error, &result, "osssa{sv}", REQUEST, "org.example.Test", "", "Save", 0) < 0 ||
	    sd_bus_message_read(result, "u", &code) <= 0 || code != 1)
		goto fail;
	result = sd_bus_message_unref(result);
	puts("Settings, multiple file URIs and save cancellation passed");
	if (sd_bus_call_method(bus, DEST, DESK, CAST, "CreateSession", &error,
	    &result, "oosa{sv}", REQUEST, SESSION, "org.example.Test", 0) < 0 ||
	    sd_bus_message_read(result, "u", &code) < 0 || code != 0)
		goto fail;
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, DESK, CAST, "SelectSources", &error,
	    &result, "oosa{sv}", REQUEST, SESSION, "org.example.Test", 0) < 0 ||
	    sd_bus_message_read(result, "u", &code) < 0 || code != 0)
		goto fail;
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, DESK, CAST, "Start", &error,
	    &result, "oossa{sv}", REQUEST, SESSION, "org.example.Test", "", 0) < 0 ||
	    sd_bus_message_read(result, "u", &code) < 0 || code != 0)
		goto fail;
	puts("Screencast returned successfully");
	result = sd_bus_message_unref(result);
	if (sd_bus_call_method(bus, DEST, SESSION, "org.freedesktop.impl.portal.Session",
	    "Close", &error, NULL, "") < 0)
		goto fail;
	sd_bus_unref(bus);
	return 0;
fail:
	fprintf(stderr, "portal reply %u, %s\n", code, error.message ? error.message : "no bus error");
	sd_bus_error_free(&error);
	sd_bus_message_unref(result);
	sd_bus_unref(bus);
	return 1;
}
