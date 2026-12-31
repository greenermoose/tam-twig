/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The applets that tam-lets runs, each in a process of its own (P15). The
 * dock draws their bar items; they draw their panels. An applet that stops,
 * hangs or breaks the rules loses its item, and the dock keeps running. */
#ifndef DOCK_APPLET_H
#define DOCK_APPLET_H

#include <stdbool.h>
#include <stddef.h>
#include <tam_jtree.h>

/* The calendar has no item of its own: a click on the clock opens its panel,
 * and it keeps the clock's settings. */
enum applet { APPLET_WEATHER, APPLET_TIDES, APPLET_AGENTS, APPLET_SYSINFO, APPLET_MONITOR,
	APPLET_CALENDAR, APPLET_COUNT };

enum applet_panel {
	APPLET_OPEN,
	APPLET_CLOSED,  /* from its side, or because it failed */
	APPLET_ENTERED, /* the pointer is over the panel */
	APPLET_LEFT,
	APPLET_PINNED,  /* used, so it stays open without the pointer */
	APPLET_BACK,    /* closed with Back to System */
};

struct applet_place {
	const char *output;
	bool bottom;
	int x;    /* left edge, logical; below 0 centers */
	int bar;  /* its height */
	int gap;  /* bar again when it does not reserve its space, or 0 */
	bool hover, back;
};

/* item: what the bar shows for applet has changed. panel: the state of the
 * panel opened last. A function below may call either when an applet fails.
 * save: replace these keys of the applet's entry in settings.json.
 * changed: the applet wrote a file that the dock reads. */
struct applet_events {
	void (*item)(enum applet applet);
	void (*panel)(enum applet applet, enum applet_panel state);
	bool (*save)(enum applet applet, tam_jtree *values);
	void (*changed)(enum applet applet);
};

/* The applet whose bar item a widget ID is, or -1. */
int applet_find(const char *id);
const char *applet_id(enum applet applet);
int applet_width(enum applet applet);

void applets_start(const struct applet_events *events);
void applets_stop(void);
/* The applet's entry in settings.json, borrowed, or NULL. The applet hears of
 * it when it starts and when it changes. */
void applet_settings(enum applet applet, tam_jtree *entry);
/* Run the applets the bar shows, by applet, and stop the others. */
void applets_update(const bool shown[APPLET_COUNT]);
/* An applet is starting or has not answered yet. */
bool applets_pending(void);
/* Give applets that failed twice another try. */
void applets_forgive(void);

/* False while there is nothing to show. */
bool applet_visible(enum applet applet);
const char *applet_label(enum applet applet);
/* The label without its icon, or "". */
const char *applet_words(enum applet applet);
/* The program that runs the applets is here. */
bool applets_installed(void);
bool applet_alert(enum applet applet);
/* Optional "#rrggbb" foreground colour for the bar icon, or "". */
const char *applet_color(enum applet applet);
/* Tide cycle position 0..999 (0=low, 250=rising, 500=high, 750=falling), or -1. */
int applet_phase(enum applet applet);

/* Ask for the panel, starting the applet if needed. One panel is open at a
 * time. False when the applet is missing or keeps failing. */
bool applet_open(enum applet applet, const struct applet_place *place);
void applet_pin_open(void);
void applet_close(void);
void applet_click(enum applet applet, bool middle);
/* One of the applet's own calls. False when it has no such call. */
bool applet_call(enum applet applet, const char *name);

#endif
