/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "applet.h"
#include "dock-data.h"
#include "dock-util.h"

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

enum {
	VERSION_SPOKEN = 1,
	LABEL_BYTES = 128,
	ANSWER_MS = 1000,     /* a press later than this expects an answer */
	FLOOD_MS = 1000,
	FLOOD_MESSAGES = 200, /* the most in FLOOD_MS */
	SETTLED_MS = 600000,  /* after this long a failure counts as the first */
};

static const struct {
	const char *id, *name;
} known[APPLET_COUNT] = {
	[APPLET_WEATHER] = { "fred.weather", "weather" },
	[APPLET_TIDES] = { "fred.tides", "tides" },
	[APPLET_AGENTS] = { "fred.agents", "agents" },
	[APPLET_SYSINFO] = { "fred.sysinfo", "sysinfo" },
	[APPLET_MONITOR] = { "fred.monitor", "monitor" },
	[APPLET_CALENDAR] = { "fred.clock", "calendar" },
};

static struct running {
	pid_t pid, leaving; /* leaving was told to stop and is not reaped yet */
	bool killed;
	tam_link_t *link;
	bool shown, ready;
	int failures;
	int64_t started, asked, window; /* ms; asked is 0 when all is answered */
	int messages;
	char label[2 * LABEL_BYTES + 2];
	size_t words; /* where the text starts in label */
	char color[8]; /* "#rrggbb" or "" */
	int phase;     /* 0..999 tide cycle position, or -1 */
	char actions[256];
	bool visible, alert;
	tam_jtree *settings;
} running[APPLET_COUNT];

static const struct applet_events *events;
static int opened = -1; /* whose panel is open or asked for */
static long serial;     /* of that panel */

int applet_find(const char *id)
{
	for (int i = 0; i < APPLET_COUNT; i++)
		if (i != APPLET_CALENDAR && !strcmp(id, known[i].id))
			return i;
	return -1;
}

const char *applet_id(enum applet applet) { return known[applet].id; }
bool applet_visible(enum applet applet) { return running[applet].visible; }

const char *applet_words(enum applet applet)
{
	return running[applet].label + running[applet].words;
}

bool applets_installed(void)
{
	DOCK_OWNED(char) *program = dock_applet_program();
	return program != NULL;
}
const char *applet_label(enum applet applet) { return running[applet].label; }
bool applet_alert(enum applet applet) { return running[applet].alert; }
const char *applet_color(enum applet applet) { return running[applet].color; }
int applet_phase(enum applet applet) { return running[applet].phase; }

static void child_ended(pid_t pid, int status, void *data)
{
	struct running *it = data;
	const char *name = known[it - running].name;
	if (pid == it->leaving) {
		it->leaving = 0;
		if (it->killed) {
			it->killed = false;
			return;
		}
	} else if (pid == it->pid) {
		it->pid = 0; /* the closed connection reports the failure */
	}
	if (WIFSIGNALED(status))
		fprintf(stderr, "tam-dock: applet %s ended with signal %d\n", name, WTERMSIG(status));
	else if (WEXITSTATUS(status) != 0)
		fprintf(stderr, "tam-dock: applet %s ended with status %d\n", name, WEXITSTATUS(status));
}

static void kill_leaving(struct running *it)
{
	if (it->leaving > 0 && !it->killed) {
		it->killed = true;
		kill(it->leaving, SIGKILL);
	}
}

/* An applet exits when its connection closes. One that has not by the next
 * update is killed. */
static void stop_applet(struct running *it)
{
	tam_link_free(it->link);
	it->link = NULL;
	if (it->pid > 0) {
		kill_leaving(it);
		it->leaving = it->pid;
		it->killed = false;
		it->pid = 0;
	}
	it->ready = it->visible = it->alert = false;
	it->asked = 0;
	it->label[0] = it->color[0] = it->actions[0] = '\0';
	it->phase = -1;
	it->words = 0;
}

/* again: the caller starts it again now, so the bar keeps its item. */
static void fail(struct running *it, const char *reason, bool again)
{
	const int applet = (int)(it - running);
	const bool settled = tam_monotonic_ms() - it->started >= SETTLED_MS;
	it->failures = settled ? 1 : it->failures + 1;
	fprintf(stderr, "tam-dock: applet %s %s; %s\n", known[applet].name, reason,
		it->failures < 2 ? "starting it again" : "leaving it out until the next reload");
	stop_applet(it);
	kill_leaving(it);
	if (opened == applet) {
		opened = -1;
		events->panel(applet, APPLET_CLOSED);
	}
	if (!again)
		events->item(applet);
}

static bool valid_hex_color(const char *s)
{
	if (!s || s[0] != '#' || strlen(s) != 7)
		return false;
	for (size_t i = 1; i < 7; i++) {
		const char c = s[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
		    (c >= 'A' && c <= 'F')))
			return false;
	}
	return true;
}

static void item_message(struct running *it, const tam_link_msg_t *msg)
{
	const char *icon = tam_link_get(msg, "icon"), *text = tam_link_get(msg, "text");
	const char *style = tam_link_get(msg, "style");
	const char *color = tam_link_get(msg, "color");
	icon = icon ? icon : "";
	text = text ? text : "";
	if (strlen(icon) > LABEL_BYTES || strlen(text) > LABEL_BYTES) {
		fail(it, "sent a label that is too long", false);
		return;
	}
	snprintf(it->label, sizeof(it->label), "%s%s%s", icon, *icon && *text ? " " : "", text);
	it->words = strlen(it->label) - strlen(text);
	if (valid_hex_color(color))
		memcpy(it->color, color, 8);
	else
		it->color[0] = '\0';
	it->phase = (int)tam_link_long(msg, "phase", 0, 999, -1);
	it->alert = style && !strcmp(style, "alert");
	it->visible = (it->label[0] || it->phase >= 0) &&
		tam_link_long(msg, "shown", 0, 1, 1) != 0;
	events->item((enum applet)(it - running));
}

static void panel_message(struct running *it, const tam_link_msg_t *msg)
{
	static const char *const states[] = {
		[APPLET_OPEN] = "open", [APPLET_CLOSED] = "closed", [APPLET_ENTERED] = "entered",
		[APPLET_LEFT] = "left", [APPLET_PINNED] = "pinned", [APPLET_BACK] = "back",
	};
	const int applet = (int)(it - running);
	const char *state = tam_link_get(msg, "state");
	it->asked = 0;
	/* A panel the dock has closed or replaced since is no news. */
	if (!state || opened != applet || tam_link_long(msg, "serial", 0, INT32_MAX, -1) != serial)
		return;
	for (size_t i = 0; i < TAM_ARRAY_LEN(states); i++) {
		if (strcmp(state, states[i]))
			continue;
		if (i == APPLET_CLOSED || i == APPLET_BACK)
			opened = -1;
		events->panel(applet, (enum applet_panel)i);
		return;
	}
}

static void save_message(struct running *it, const tam_link_msg_t *msg)
{
	const char *json = tam_link_get(msg, "json");
	tam_jtree *values = json ? tam_jtree_parse_strict(json, strlen(json),
		TAM_JTREE_OBJECT) : NULL;
	if (!values) {
		fail(it, "sent settings that are not valid", false);
		return;
	}
	const bool ok = events->save((enum applet)(it - running), values);
	tam_jtree_put(values);
	if (it->link)
		tam_link_send(it->link, "saved", "ok", ok ? "1" : "0", NULL);
}

static void on_message(tam_link_t *link, const tam_link_msg_t *msg, void *data)
{
	(void)link;
	struct running *it = data;
	const int64_t now = tam_monotonic_ms();
	if (now - it->window >= FLOOD_MS) {
		it->window = now;
		it->messages = 0;
	}
	if (++it->messages > FLOOD_MESSAGES) {
		fail(it, "sent too many messages", false);
		return;
	}
	if (!it->ready) {
		const char *actions = tam_link_get(msg, "actions");
		if (strcmp(msg->name, "ready") ||
		    tam_link_long(msg, "version", 1, INT32_MAX, 0) != VERSION_SPOKEN) {
			fail(it, "speaks another version", false);
			return;
		}
		if (actions && strlen(actions) < sizeof(it->actions))
			strcpy(it->actions, actions);
		it->ready = true;
	} else if (!strcmp(msg->name, "item")) {
		item_message(it, msg);
	} else if (!strcmp(msg->name, "panel")) {
		panel_message(it, msg);
	} else if (!strcmp(msg->name, "save")) {
		save_message(it, msg);
	} else if (!strcmp(msg->name, "changed")) {
		events->changed((enum applet)(it - running));
	} else if (!strcmp(msg->name, "done")) {
		it->asked = 0;
	}
}

static void on_end(tam_link_t *link, int error, void *data)
{
	(void)link;
	fail(data, error == 0 ? "stopped" : error == EPROTO ? "sent a message that is not valid" :
		error == ENOBUFS ? "does not read its messages" : strerror(error), false);
}

/* Start it with one end of a connection as its standard input. */
static bool start_applet(struct running *it)
{
	if (it->link)
		return true;
	const int applet = (int)(it - running);
	DOCK_OWNED(char) *program = dock_applet_program();
	int pair[2];
	if (!program || it->failures >= 2 ||
	    socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0)
		return false;
	posix_spawn_file_actions_t files;
	posix_spawnattr_t attributes;
	sigset_t none, usual;
	sigemptyset(&none);
	sigfillset(&usual);
	posix_spawn_file_actions_init(&files);
	posix_spawnattr_init(&attributes);
	char *argv[] = { program, (char *)known[applet].name, NULL };
	int error = posix_spawn_file_actions_adddup2(&files, pair[1], STDIN_FILENO);
	if (!error)
		error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP |
			POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
	posix_spawnattr_setsigmask(&attributes, &none);
	posix_spawnattr_setsigdefault(&attributes, &usual);
	if (!error)
		error = posix_spawn(&it->pid, program, &files, &attributes, argv, environ);
	posix_spawnattr_destroy(&attributes);
	posix_spawn_file_actions_destroy(&files);
	close(pair[1]);
	it->started = it->window = tam_monotonic_ms();
	it->messages = 0;
	if (error) {
		it->pid = 0;
	} else {
		(void)tam_loop_add_child(atom_main_loop(), it->pid, child_ended, it);
		it->link = tam_link_new(atom_main_loop(), pair[0], on_message, on_end, it);
	}
	if (!it->link) {
		close(pair[0]);
		fail(it, error ? "cannot start" : "has no connection", false);
		return false;
	}
	const char *entry = it->settings ? tam_jtree_format(it->settings, TAM_JTREE_COMPACT) : NULL;
	if (tam_link_send(it->link, "hello", "version", "1", "id", known[applet].id,
	    entry ? "settings" : (const char *)NULL, entry, (const char *)NULL) != 0) {
		/* Longer than a message can be. */
		fprintf(stderr, "tam-dock: applet %s starts without its settings: %s\n",
			known[applet].name, strerror(errno));
		tam_link_send(it->link, "hello", "version", "1", "id", known[applet].id, NULL);
	}
	return true;
}

/* Note a question. A press that finds an old one unanswered replaces the
 * applet, so no timer has to watch it. */
static bool ask(struct running *it)
{
	const int64_t now = tam_monotonic_ms();
	if (it->link && it->asked && now - it->asked > ANSWER_MS)
		fail(it, "does not answer", true);
	if (!start_applet(it)) {
		events->item((enum applet)(it - running));
		return false;
	}
	if (!it->asked)
		it->asked = now;
	return true;
}

bool applet_open(enum applet applet, const struct applet_place *place)
{
	applet_close();
	struct running *it = &running[applet];
	if (!ask(it))
		return false;
	char x[16], bar[16], gap[16], number[24];
	snprintf(x, sizeof(x), "%d", place->x);
	snprintf(bar, sizeof(bar), "%d", place->bar);
	snprintf(gap, sizeof(gap), "%d", place->gap);
	serial = serial == INT32_MAX ? 1 : serial + 1;
	snprintf(number, sizeof(number), "%ld", serial);
	opened = applet;
	/* Without x the applet centers its panel. */
	return tam_link_send(it->link, "open", "output", place->output,
		"edge", place->bottom ? "bottom" : "top", "bar", bar, "gap", gap, "serial", number,
		"hover", place->hover ? "1" : "0", "back", place->back ? "1" : "0",
		place->x < 0 ? (const char *)NULL : "x", x, (const char *)NULL) == 0;
}

void applet_close(void)
{
	if (opened < 0)
		return;
	struct running *it = &running[opened];
	opened = -1;
	if (it->link)
		tam_link_send(it->link, "close", NULL);
}

void applet_click(enum applet applet, bool middle)
{
	struct running *it = &running[applet];
	if (ask(it))
		tam_link_send(it->link, "click", "button", middle ? "middle" : "right", NULL);
}

bool applet_call(enum applet applet, const char *name)
{
	struct running *it = &running[applet];
	const size_t length = strlen(name);
	bool found = false;
	for (const char *at = it->actions; length && *at && !found; ) {
		const size_t part = strcspn(at, ",");
		found = part == length && !strncmp(at, name, part);
		at += part + (at[part] == ',');
	}
	if (!found || !ask(it))
		return false;
	tam_link_send(it->link, "action", "name", name, NULL);
	return true;
}

void applet_settings(enum applet applet, tam_jtree *entry)
{
	struct running *it = &running[applet];
	if (it->settings == entry)
		return;
	const bool same = tam_jtree_equal(it->settings, entry);
	tam_jtree_put(it->settings);
	it->settings = tam_jtree_get(entry);
	if (same || !it->link)
		return;
	const char *json = entry ? tam_jtree_format(entry, TAM_JTREE_COMPACT) : "{}";
	if (!json || tam_link_send(it->link, "settings", "json", json, NULL) != 0)
		fprintf(stderr, "tam-dock: applet %s did not get its new settings: %s\n",
			known[applet].name, strerror(errno));
}

void applets_update(const bool shown[APPLET_COUNT])
{
	for (int i = 0; i < APPLET_COUNT; i++) {
		struct running *it = &running[i];
		/* The calendar and the monitor, once started, stay: a helper one runs
		 * outlives its panel, and so does a staged or previewed layout. */
		it->shown = shown[i] ||
			((i == APPLET_CALENDAR || i == APPLET_MONITOR) && it->link);
		kill_leaving(it);
		if (shown[i])
			(void)start_applet(it);
		else if (!it->shown && it->link && opened != i)
			stop_applet(it);
	}
}

bool applets_pending(void)
{
	for (int i = 0; i < APPLET_COUNT; i++)
		if (running[i].link && (running[i].asked || !running[i].ready))
			return true;
	return false;
}

void applets_forgive(void)
{
	for (int i = 0; i < APPLET_COUNT; i++)
		running[i].failures = 0;
}

void applets_start(const struct applet_events *handlers)
{
	events = handlers;
	for (int i = 0; i < APPLET_COUNT; i++)
		running[i].phase = -1;
}

void applets_stop(void)
{
	opened = -1;
	for (int i = 0; i < APPLET_COUNT; i++) {
		stop_applet(&running[i]);
		if (running[i].leaving > 0)
			kill(running[i].leaving, SIGTERM);
		DOCK_CLEAR(&running[i].settings, tam_jtree_put);
	}
}
