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

enum notify_urgency { NOTIFY_LOW, NOTIFY_NORMAL, NOTIFY_CRITICAL };
enum { NOTIFY_ACTION_LIMIT = 3, NOTIFY_LIVE_LIMIT = 5 };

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
	bool default_action;
	char **exec;          /* literal argv from tamlinux-exec-argv, or NULL */
	int64_t expire_ms;    /* 0 stays until dismissed */
	int timer;
	void *view;           /* owned by the view */
};

struct notify_view {
	/* Draw a new item, or redraw one that was replaced. */
	void (*show)(struct notify_item *item);
	/* The item is about to be freed. */
	void (*hide)(struct notify_item *item);
};

void notify_start(const struct notify_view *view);
void notify_stop(void);
/* Whether this process holds the bus name. */
bool notify_active(void);
/* Live items, oldest first. */
size_t notify_count(void);
struct notify_item *notify_at(size_t index);

/* User actions, by id so a stale click does nothing. A NULL key is a click
 * on the notification itself. */
void notify_invoke(uint32_t id, const char *key);
void notify_dismiss(uint32_t id);

/* tam-shell notifications <method> [arg]. Returns false for a bad call. */
bool notify_command(int argc, const char *const *argv, char *reply, size_t size);

#endif
