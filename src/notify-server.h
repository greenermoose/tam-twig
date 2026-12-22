/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The session's org.freedesktop.Notifications server. It owns the bus name,
 * the live notifications and their timeouts. A view draws them; it calls back
 * here when the user acts. Runs on the dock's main loop. */
#ifndef DOCK_NOTIFY_SERVER_H
#define DOCK_NOTIFY_SERVER_H

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum notify_urgency { NOTIFY_LOW, NOTIFY_NORMAL, NOTIFY_CRITICAL };
enum { NOTIFY_ACTION_LIMIT = 3, NOTIFY_LIVE_LIMIT = 5, NOTIFY_HISTORY_LIMIT = 50 };

struct notify_action {
	char *key, *label;
};

struct notify_item {
	uint32_t id;
	enum notify_urgency urgency;
	char *app, *summary, *body, *glyph;
	GdkPixbuf *image;
	struct notify_action actions[NOTIFY_ACTION_LIMIT];
	size_t action_count;
	bool default_action, transient;
	char **exec;          /* literal argv from tamlinux-exec-argv, or NULL */
	int64_t expire_ms;    /* 0 stays until dismissed */
	int timer;
	void *view;           /* owned by the view */
};

/* What the history keeps. It lives in memory only: message text is never
 * written to disk. */
struct notify_record {
	uint32_t id;
	enum notify_urgency urgency;
	char *app, *summary, *body, *glyph;
	time_t when;
	bool seen;
};

struct notify_view {
	/* Draw a new item, or redraw one that was replaced. */
	void (*show)(struct notify_item *item);
	/* The item is about to be freed. */
	void (*hide)(struct notify_item *item);
};

/* changed runs after the history, the unseen count or silencing changes. */
void notify_start(const struct notify_view *view, void (*changed)(void));
void notify_stop(void);
/* Whether this process holds the bus name. */
bool notify_active(void);
/* Live items, oldest first. */
size_t notify_count(void);
struct notify_item *notify_at(size_t index);

/* Do Not Disturb: ordinary notifications go to the history only. Critical
 * ones and Tamlinux's own replies to an action still show. The state
 * survives a restart. */
bool notify_silenced(void);
void notify_silence(bool on);

/* Newest first. */
size_t notify_history_count(void);
const struct notify_record *notify_history_at(size_t index);
void notify_history_clear(void);
size_t notify_unseen(void);
void notify_mark_seen(void);

/* User actions, by id so a stale click does nothing. A NULL key is a click
 * on the notification itself. */
void notify_invoke(uint32_t id, const char *key);
void notify_dismiss(uint32_t id);

/* tam-shell notifications <method> [arg]. Returns false for a bad call. */
bool notify_command(int argc, const char *const *argv, char *reply, size_t size);

#endif
