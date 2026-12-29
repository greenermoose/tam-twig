/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The page that the gear opens: network, Bluetooth, sound, keyboard and
 * display, each with its state and a quick action, then a button for
 * everything else. */
#include "system-panel.h"

#include "applet.h"
#include "audio-widget.h"
#include "bluetooth-widget.h"
#include "display-widget.h"
#include "dock-util.h"
#include "keyboard-widget.h"
#include "network-widget.h"
#include "notify-server.h"
#include "power-widget.h"
#include "tray-widget.h"

#include <stdio.h>
#include <string.h>

enum { TEXT = 192, PAIR_GAP = 6 };

/* The open page. All of it goes when root does. */
static struct {
	atom_widget *root, *pair;
	atom_widget *state[SYSTEM_CONTROLS], *action[SYSTEM_CONTROLS];
	GPtrArray *names;
	int width;
	system_pick_cb pick;
	void *data;
} ui;

static const struct {
	const char *name;
	int applet; /* or -1 */
	const char *glyph; /* or NULL when it follows the state */
} items[SYSTEM_ITEMS] = {
	[SYSTEM_NETWORK] = { "Network", -1, NULL },
	[SYSTEM_BLUETOOTH] = { "Bluetooth", -1, NULL },
	[SYSTEM_SOUND] = { "Sound", -1, NULL },
	[SYSTEM_KEYBOARD] = { "Keyboard", -1, "\xf3\xb0\x8c\x8c" }, /* 󰌌 */
	[SYSTEM_DISPLAY] = { "Display", -1, NULL },
	[SYSTEM_SYSINFO] = { "System information", APPLET_SYSINFO, "\xf3\xb0\x8d\x9b" },
	[SYSTEM_NOTIFY] = { "Notifications", -1, NULL },
	[SYSTEM_TRAY] = { "Tray icons", -1, "\xf3\xb0\x80\xbb" }, /* 󰀻 */
	[SYSTEM_POWER] = { "Battery", -1, NULL },
	[SYSTEM_WEATHER] = { "Weather", APPLET_WEATHER, "\xf3\xb0\x96\x95" }, /* 󰖕 */
	[SYSTEM_TIDES] = { "Tides", APPLET_TIDES, "\xf3\xb0\x9e\x8d" }, /* 󰞍 */
	[SYSTEM_AGENTS] = { "Agents", APPLET_AGENTS, "\xf3\xb1\x9a\xa3" },
};

const char *system_item_name(enum system_item item) { return items[item].name; }

int system_item_applet(enum system_item item) { return items[item].applet; }

const char *system_item_glyph(enum system_item item)
{
	switch (item) {
	case SYSTEM_NETWORK: return network_label();
	case SYSTEM_BLUETOOTH: return bluetooth_label();
	case SYSTEM_SOUND: return audio_label();
	case SYSTEM_DISPLAY: return display_label();
	case SYSTEM_NOTIFY:
		return notify_silenced() ? "\xf3\xb0\x82\x9b" : "\xf3\xb0\x82\x9a"; /* 󰂛 󰂚 */
	case SYSTEM_POWER: return power_label();
	default: return items[item].glyph;
	}
}

bool system_item_exists(enum system_item item)
{
	switch (item) {
	case SYSTEM_BLUETOOTH: return bluetooth_visible();
	case SYSTEM_TRAY: return tray_visible();
	case SYSTEM_POWER: return power_visible();
	default: return items[item].applet < 0 || applets_installed();
	}
}

/* The first line of a tooltip, or the line that starts with prefix. */
static bool tooltip_line(const char *tooltip, const char *prefix, char *text, size_t size)
{
	for (const char *line = tooltip; line && *line; ) {
		const size_t length = strcspn(line, "\n");
		if (!prefix || g_str_has_prefix(line, prefix)) {
			snprintf(text, size, "%.*s", (int)length, line);
			return true;
		}
		line += length;
		line += *line == '\n';
	}
	if (size)
		*text = '\0';
	return false;
}

static void bluetooth_state(char *text, size_t size)
{
	char line[TEXT], device[TEXT] = "";
	tooltip_line(bluetooth_tooltip(), NULL, line, sizeof(line));
	const char *next = strchr(bluetooth_tooltip(), '\n');
	const bool on = !strcmp(line, "Bluetooth on");
	if (on && next && next[1] != '\n')
		tooltip_line(next + 1, NULL, device, sizeof(device));
	g_strlcpy(text, *device ? device : on ? "On, nothing connected" :
		!strcmp(line, "Bluetooth off") ? "Off" : line, size);
}

static void display_state(char *text, size_t size)
{
	char night[TEXT];
	tooltip_line(display_tooltip(), "Brightness", text, size);
	if (g_str_has_suffix(text, "unsupported"))
		*text = '\0';
	tooltip_line(display_tooltip(), "Night light", night, sizeof(night));
	night[strcspn(night, "\xc2")] = '\0'; /* up to the middle dot */
	g_strchomp(night);
	if (*text && *night) {
		*night = (char)g_ascii_tolower(*night);
		g_strlcat(text, ", ", size);
	}
	g_strlcat(text, night, size);
}

void system_item_state(enum system_item item, char *text, size_t size)
{
	char line[TEXT];
	*text = '\0';
	switch (item) {
	case SYSTEM_NETWORK:
		tooltip_line(network_tooltip(), NULL, text, size);
		break;
	case SYSTEM_BLUETOOTH:
		bluetooth_state(text, size);
		break;
	case SYSTEM_SOUND:
		if (tooltip_line(audio_tooltip(), "Output: ", line, sizeof(line)))
			g_strlcpy(text, line + strlen("Output: "), size);
		break;
	case SYSTEM_KEYBOARD:
		g_strlcpy(text, "Layout and shortcuts", size);
		break;
	case SYSTEM_DISPLAY:
		display_state(text, size);
		break;
	case SYSTEM_POWER:
		tooltip_line(power_tooltip(), NULL, text, size);
		break;
	case SYSTEM_NOTIFY:
		if (notify_unseen())
			snprintf(text, size, "%zu unread", notify_unseen());
		else
			g_strlcpy(text, notify_silenced() ? "Silenced" : "Nothing unread", size);
		break;
	case SYSTEM_WEATHER: case SYSTEM_TIDES: case SYSTEM_AGENTS: case SYSTEM_SYSINFO:
		g_strlcpy(text, applet_words(items[item].applet), size);
		break;
	default:
		break;
	}
}

static void page_gone(atom_widget *root, void *data)
{
	(void)data;
	if (ui.root != root)
		return;
	g_ptr_array_free(ui.names, true);
	memset(&ui, 0, sizeof(ui));
}

static void quick_action(atom_widget *button, void *data)
{
	(void)button;
	switch (GPOINTER_TO_UINT(data)) {
	case SYSTEM_BLUETOOTH: bluetooth_toggle_power(); break;
	case SYSTEM_SOUND: audio_toggle_mute(); break;
	case SYSTEM_DISPLAY: display_toggle_nightlight(); break;
	default: break;
	}
}

/* Each button says what a press does, so it changes with the state. */
static const char *action_text(enum system_item item)
{
	char line[TEXT];
	switch (item) {
	case SYSTEM_BLUETOOTH:
		tooltip_line(bluetooth_tooltip(), NULL, line, sizeof(line));
		return !strcmp(line, "Bluetooth off") ? "Turn on" : "Turn off";
	case SYSTEM_SOUND:
		return audio_muted() ? "Unmute" : "Mute";
	case SYSTEM_DISPLAY:
		tooltip_line(display_tooltip(), "Night light", line, sizeof(line));
		return g_str_has_prefix(line, "Night light on") ? "Night light off" : "Night light on";
	default:
		return NULL;
	}
}

static void more_clicked(atom_widget *button, void *data)
{
	(void)button;
	if (ui.pick)
		ui.pick(GPOINTER_TO_UINT(data), ui.data);
}

static atom_widget *add_line(enum system_item item)
{
	char text[TEXT];
	atom_widget *line = atom_box_add(ui.root, ATOM_HORIZONTAL);
	atom_widget *glyph = atom_label_add(line, system_item_glyph(item));
	atom_widget *words = atom_box_add(line, ATOM_VERTICAL);
	if (!words)
		return NULL;
	atom_style(line, "card");
	atom_box_padding_set(line, 8);
	atom_box_spacing_set(line, 8);
	atom_min_size(glyph, 24, 0);
	atom_align(glyph, ATOM_FILL, ATOM_CENTER);
	atom_box_padding_set(words, 0);
	atom_box_spacing_set(words, 0);
	atom_expand(words, 1, 0);
	atom_label_add(words, items[item].name);
	system_item_state(item, text, sizeof(text));
	ui.state[item] = atom_label_add(words, text);
	atom_style(ui.state[item], "small");
	atom_widget *action = NULL;
	if (item == SYSTEM_KEYBOARD)
		action = keyboard_layout_add(line, true);
	else if (action_text(item))
		action = ui.action[item] = dock_button_add(line, action_text(item),
			quick_action, GUINT_TO_POINTER(item));
	if (action)
		atom_align(action, ATOM_FILL, ATOM_CENTER);
	atom_widget *more = dock_button_add(line, "More", more_clicked, GUINT_TO_POINTER(item));
	atom_align(more, ATOM_FILL, ATOM_CENTER);
	g_ptr_array_add(ui.names, g_strdup(items[item].name));
	return more;
}

/* Two on a line, all as wide. */
atom_widget *system_panel_button(const char *text, const char *name, atom_cb cb, void *data)
{
	if (!ui.root)
		return NULL;
	/* One on a line where the display is too narrow for two. */
	const bool pairs = ui.width >= SYSTEM_WIDTH - 16;
	const bool second = pairs && ui.pair;
	atom_widget *line = second ? ui.pair : atom_box_add(ui.root, ATOM_HORIZONTAL);
	if (!line)
		return NULL;
	if (!second) {
		atom_box_padding_set(line, 0);
		atom_box_spacing_set(line, PAIR_GAP);
	}
	atom_widget *button = dock_button_add(line, text, cb, data);
	if (!button)
		return NULL;
	atom_min_size(button, pairs ? (ui.width - PAIR_GAP) / 2 : ui.width, 0);
	ui.pair = second ? NULL : line;
	g_ptr_array_add(ui.names, g_strdup(name));
	return button;
}

bool system_panel(atom_widget *page, int width, const bool extra[SYSTEM_ITEMS],
	enum system_item from, system_pick_cb pick, void *data)
{
	atom_widget *root = atom_box_add(page, ATOM_VERTICAL);
	if (!root || atom_on(root, ATOM_DESTROY, page_gone, NULL) != 0)
		return false;
	atom_box_padding_set(root, 0);
	atom_box_spacing_set(root, 6);
	memset(&ui, 0, sizeof(ui));
	ui.width = width - 16;
	atom_min_size(root, ui.width, 0);
	ui.root = root;
	ui.names = g_ptr_array_new_with_free_func(g_free);
	ui.pick = pick;
	ui.data = data;
	for (size_t i = 0; i < SYSTEM_CONTROLS; i++) {
		atom_widget *more = system_item_exists(i) ? add_line(i) : NULL;
		if (i == SYSTEM_NETWORK && !more)
			return false;
		if (i == SYSTEM_NETWORK || (more && i == from))
			atom_focus(more);
	}
	for (size_t i = SYSTEM_CONTROLS; i < SYSTEM_ITEMS; i++) {
		if (!system_item_exists(i) || (i >= SYSTEM_WEATHER && !extra[i]))
			continue;
		char text[TEXT];
		snprintf(text, sizeof(text), "%s  %s", system_item_glyph(i), items[i].name);
		/* What left the bar says here what it said there. */
		const bool words = i >= SYSTEM_WEATHER && *applet_words(items[i].applet);
		atom_widget *button = system_panel_button(
			words ? applet_label(items[i].applet) : text, items[i].name,
			more_clicked, GUINT_TO_POINTER(i));
		if (button && i == from)
			atom_focus(button);
	}
	return true;
}

bool system_panel_open(void) { return ui.root != NULL; }

void system_panel_changed(void)
{
	char text[TEXT];
	for (size_t i = 0; ui.root && i < SYSTEM_CONTROLS; i++) {
		if (ui.state[i]) {
			system_item_state(i, text, sizeof(text));
			atom_label_text_set(ui.state[i], text);
		}
		if (ui.action[i])
			atom_button_text_set(ui.action[i], action_text(i));
	}
}

bool system_panel_lists(const char *name)
{
	return ui.root && g_ptr_array_find_with_equal_func(ui.names, name, g_str_equal, NULL);
}

void system_panel_report(GString *out)
{
	for (guint i = 0; ui.root && i < ui.names->len; i++)
		g_string_append_printf(out, "%s%s", i ? ", " : "", (char *)ui.names->pdata[i]);
}
