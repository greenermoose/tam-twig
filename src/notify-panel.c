/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "notify-panel.h"
#include "dock-util.h"
#include "notify-server.h"

#include <glib.h>
#include <stdio.h>

#define BELL "\U000F009A"
#define BELL_OFF "\U000F009B"

static atom_widget *panel_root, *panel_content;
static bool drawing;

const char *notify_label(void)
{
	static char label[32];
	size_t unseen = notify_unseen();
	const char *bell = notify_silenced() ? BELL_OFF : BELL;
	if (unseen)
		snprintf(label, sizeof(label), "%s %zu", bell, unseen);
	else
		g_strlcpy(label, bell, sizeof(label));
	return label;
}

static void on_silence(atom_widget *button, void *data)
{
	(void)button;
	(void)data;
	notify_silence(!notify_silenced());
}

static void on_clear(atom_widget *button, void *data)
{
	(void)button;
	(void)data;
	notify_history_clear();
}

static atom_widget *plain_box(atom_widget *parent, enum atom_orient orient, int spacing)
{
	atom_widget *box = atom_box_add(parent, orient);
	atom_box_padding_set(box, 0);
	atom_box_spacing_set(box, spacing);
	return box;
}

static void record_add(atom_widget *col, const struct notify_record *record)
{
	char when[32] = "";
	time_t now = time(NULL);
	struct tm at, today;
	if (localtime_r(&record->when, &at) && localtime_r(&now, &today))
		strftime(when, sizeof(when), at.tm_yday == today.tm_yday && at.tm_year == today.tm_year ?
			"%H:%M" : "%a %H:%M", &at);
	atom_widget *card = atom_box_add(col, ATOM_VERTICAL);
	atom_style(card, "card");
	atom_box_spacing_set(card, 2);
	atom_widget *head = plain_box(card, ATOM_HORIZONTAL, 6);
	g_autofree char *title = g_strconcat(record->glyph ? record->glyph : "",
		record->glyph && *record->glyph ? " " : "",
		*record->summary ? record->summary : record->app, NULL);
	atom_widget *summary = atom_label_add(head, title);
	atom_style(summary, record->urgency == NOTIFY_CRITICAL ? "danger" : "heading");
	atom_expand(summary, 1, 0);
	atom_style(atom_label_add(head, when), "small");
	if (*record->body)
		atom_label_wrap_set(atom_label_add(card, record->body), true);
	/* Tamlinux's own notices need no sender line. */
	if (*record->app && *record->summary && !g_str_has_prefix(record->app, "tamlinux"))
		atom_style(atom_label_add(card, record->app), "small");
}

static void draw(void)
{
	drawing = true;
	notify_mark_seen();
	drawing = false;
	atom_del(panel_content);
	panel_content = plain_box(panel_root, ATOM_VERTICAL, 8);
	if (!panel_content)
		return;
	atom_expand(panel_content, 1, 1);
	atom_widget *head = plain_box(panel_content, ATOM_HORIZONTAL, 8);
	atom_widget *title = atom_label_add(head, "Notifications");
	atom_style(title, "title");
	atom_expand(title, 1, 0);
	dock_button_add(head, notify_silenced() ? "Allow" : "Silence", on_silence, NULL);
	atom_widget *clear = dock_button_add(head, "Clear", on_clear, NULL);
	size_t count = notify_history_count();
	atom_disabled_set(clear, !count);
	if (notify_silenced())
		atom_style(atom_label_add(panel_content, "Silenced: only critical ones show"), "small");
	if (!count) {
		atom_style(atom_label_add(panel_content, notify_active() ? "No notifications" :
			"Another program handles notifications"), "muted");
		return;
	}
	atom_widget *scroller = atom_scroller_add(panel_content);
	atom_expand(scroller, 1, 1);
	atom_scroller_keyboard_set(scroller, true);
	atom_widget *col = atom_box_add(scroller, ATOM_VERTICAL);
	atom_box_padding_set(col, 0);
	atom_box_spacing_set(col, 6);
	for (size_t i = 0; col && i < count; i++)
		record_add(col, notify_history_at(i));
}

static void destroyed(atom_widget *widget, void *data)
{
	(void)data;
	if (widget == panel_root)
		panel_root = panel_content = NULL;
}

bool notify_panel(atom_widget *parent, void (*close_cb)(void))
{
	(void)close_cb;
	atom_widget *root = plain_box(parent, ATOM_VERTICAL, 0);
	if (!root || atom_on(root, ATOM_DESTROY, destroyed, NULL) != 0) {
		atom_del(root);
		return false;
	}
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 8);
	panel_root = root;
	panel_content = NULL;
	draw();
	return panel_content != NULL;
}

void notify_panel_refresh(void)
{
	if (panel_root && !drawing)
		draw();
}
