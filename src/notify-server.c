/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "notify-server.h"
#include "dock-bus.h"
#include "dock-json.h"

#include <glib.h>
#include <tam.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NAME "org.freedesktop.Notifications"
#define PATH "/org/freedesktop/Notifications"

enum { SUMMARY_LIMIT = 200, BODY_LIMIT = 1000, BODY_LINES = 12, APP_LIMIT = 80,
	LABEL_LIMIT = 40, KEY_LIMIT = 128, GLYPH_LIMIT = 4,
	EXEC_BYTES = 16384, EXEC_ARGS = 64,
	IMAGE_SIZE = 128, IMAGE_DIMENSION = 16384, IMAGE_BYTES = 32 * 1024 * 1024,
	LOW_MS = 3000, NORMAL_MS = 5000, EXPIRE_MAX_MS = 60 * 60 * 1000 };
enum close_reason { EXPIRED = 1, DISMISSED = 2, CLOSED = 3, DROPPED = 4 };

static struct dock_bus service;
static const struct notify_view *view;
static struct notify_item *live[NOTIFY_LIVE_LIMIT];
static size_t live_count;
static uint32_t last_id;
static tam_dbus_id_t object;
static bool active, reported, silenced;
static struct notify_record *history[NOTIFY_HISTORY_LIMIT]; /* newest first */
static size_t history_count;
static void (*changed)(void);

/* ---------- text and images from other programs ---------- */

/* Plain text for display: control and direction-override characters go, and
 * the result is cut to a number of characters and lines. */
static char *clean(const char *text, size_t limit, int lines)
{
	GString *out = g_string_new(NULL);
	size_t count = 0;
	int line = 1;
	for (const char *p = text ? text : ""; *p; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);
		if (c == '\n' || c == '\t' || c == 0x2028 || c == 0x2029) {
			if (c != '\t' && line < lines) {
				if (out->len) {
					g_string_append_c(out, '\n');
					line++;
				}
				continue;
			}
			c = ' ';
		}
		if (g_unichar_iscntrl(c) || (c >= 0x202a && c <= 0x202e) ||
		    (c >= 0x2066 && c <= 0x2069) || c == 0x200e || c == 0x200f)
			continue;
		if (count++ == limit) {
			g_string_append(out, "…");
			break;
		}
		g_string_append_unichar(out, c);
	}
	return g_strstrip(g_string_free(out, FALSE));
}

static GdkPixbuf *shrink(GdkPixbuf *image)
{
	int w = gdk_pixbuf_get_width(image), h = gdk_pixbuf_get_height(image);
	if (w <= IMAGE_SIZE && h <= IMAGE_SIZE)
		return gdk_pixbuf_copy(image);
	double scale = (double)IMAGE_SIZE / MAX(w, h);
	return gdk_pixbuf_scale_simple(image, MAX(1, (int)(w * scale)),
		MAX(1, (int)(h * scale)), GDK_INTERP_BILINEAR);
}

/* A regular file only, opened once so a pipe or a swapped path cannot
 * block the dock. */
static GdkPixbuf *image_file(const char *name)
{
	if (!name || !*name)
		return NULL;
	g_autofree char *path = g_str_has_prefix(name, "file://") ?
		g_filename_from_uri(name, NULL, NULL) : g_strdup(name);
	if (!path || *path != '/')
		return NULL;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	GdkPixbuf *image = NULL;
	struct stat info;
	char self[48];
	int w = 0, h = 0;
	snprintf(self, sizeof(self), "/proc/self/fd/%d", fd);
	if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size <= IMAGE_BYTES &&
	    gdk_pixbuf_get_file_info(self, &w, &h) && w > 0 && h > 0 &&
	    w <= IMAGE_DIMENSION && h <= IMAGE_DIMENSION)
		image = w <= IMAGE_SIZE && h <= IMAGE_SIZE ?
			gdk_pixbuf_new_from_file(self, NULL) :
			gdk_pixbuf_new_from_file_at_scale(self, IMAGE_SIZE, IMAGE_SIZE, TRUE, NULL);
	close(fd);
	return image;
}

static bool next_int(DBusMessageIter *iter, int type, void *value)
{
	if (dbus_message_iter_get_arg_type(iter) != type)
		return false;
	dbus_message_iter_get_basic(iter, value);
	dbus_message_iter_next(iter);
	return true;
}

/* image-data is (iiibiiay): width, height, rowstride, alpha, bits, channels
 * and pixels. Every size is the sender's claim, so check it against the
 * bytes that arrived. */
static GdkPixbuf *image_data(DBusMessageIter *value)
{
	DBusMessageIter fields, bytes;
	dbus_int32_t w, h, stride, bits, channels;
	dbus_bool_t alpha;
	if (!dock_bus_child(value, DBUS_TYPE_STRUCT, &fields) ||
	    !next_int(&fields, DBUS_TYPE_INT32, &w) ||
	    !next_int(&fields, DBUS_TYPE_INT32, &h) ||
	    !next_int(&fields, DBUS_TYPE_INT32, &stride) ||
	    !next_int(&fields, DBUS_TYPE_BOOLEAN, &alpha) ||
	    !next_int(&fields, DBUS_TYPE_INT32, &bits) ||
	    !next_int(&fields, DBUS_TYPE_INT32, &channels) ||
	    dbus_message_iter_get_arg_type(&fields) != DBUS_TYPE_ARRAY ||
	    dbus_message_iter_get_element_type(&fields) != DBUS_TYPE_BYTE)
		return NULL;
	dbus_message_iter_recurse(&fields, &bytes);
	const unsigned char *pixels = NULL;
	int length = 0;
	dbus_message_iter_get_fixed_array(&bytes, &pixels, &length);
	if (!pixels || bits != 8 || channels != (alpha ? 4 : 3) || w < 1 || h < 1 ||
	    w > IMAGE_DIMENSION || h > IMAGE_DIMENSION || stride < w * channels ||
	    (int64_t)stride * (h - 1) + (int64_t)w * channels > length)
		return NULL;
	GdkPixbuf *borrowed = gdk_pixbuf_new_from_data(pixels, GDK_COLORSPACE_RGB,
		alpha, 8, w, h, stride, NULL, NULL);
	GdkPixbuf *image = borrowed ? shrink(borrowed) : NULL;
	g_clear_object(&borrowed);
	return image;
}

/* The click command: a JSON array of words, run as they are. */
static char **exec_words(const char *json)
{
	size_t size = json ? strlen(json) : 0;
	if (!size || size > EXEC_BYTES)
		return NULL;
	dock_json *doc = dock_json_parse_n(json, size, 2);
	size_t count = dock_json_is_type(doc, DOCK_JSON_ARRAY) ? dock_json_array_length(doc) : 0;
	char **words = NULL;
	if (count && count <= EXEC_ARGS) {
		words = g_new0(char *, count + 1);
		for (size_t i = 0; i < count; i++) {
			dock_json *word = dock_json_array_get_idx(doc, i);
			const char *text = dock_json_is_type(word, DOCK_JSON_STRING) ?
				dock_json_get_string(word) : NULL;
			if (!text || strlen(text) != dock_json_get_string_len(word) || (!i && !*text)) {
				g_clear_pointer(&words, g_strfreev);
				break;
			}
			words[i] = g_strdup(text);
		}
	}
	dock_json_put(doc);
	return words;
}

/* ---------- history and silencing ---------- */

static void record_free(struct notify_record *record)
{
	g_free(record->app);
	g_free(record->summary);
	g_free(record->body);
	g_free(record->glyph);
	g_free(record);
}

static void history_drop(size_t index)
{
	record_free(history[index]);
	memmove(&history[index], &history[index + 1],
		(--history_count - index) * sizeof(history[0]));
}

/* A replacement moves its entry to the top with the new text. */
static void history_add(const struct notify_item *item, bool replaces)
{
	for (size_t i = 0; replaces && i < history_count; i++) {
		if (history[i]->id == item->id) {
			history_drop(i);
			break;
		}
	}
	if (item->transient)
		return;
	if (history_count == NOTIFY_HISTORY_LIMIT)
		history_drop(history_count - 1);
	struct notify_record *record = g_new0(struct notify_record, 1);
	*record = (struct notify_record){
		.id = item->id, .urgency = item->urgency, .app = g_strdup(item->app),
		.summary = g_strdup(item->summary), .body = g_strdup(item->body),
		.glyph = g_strdup(item->glyph), .when = time(NULL),
	};
	memmove(&history[1], &history[0], history_count++ * sizeof(history[0]));
	history[0] = record;
}

static void history_seen(uint32_t id)
{
	for (size_t i = 0; i < history_count; i++)
		if (history[i]->id == id)
			history[i]->seen = true;
}

size_t notify_history_count(void)
{
	return history_count;
}

const struct notify_record *notify_history_at(size_t index)
{
	return index < history_count ? history[index] : NULL;
}

void notify_history_clear(void)
{
	if (!history_count)
		return;
	while (history_count)
		history_drop(history_count - 1);
	changed();
}

size_t notify_unseen(void)
{
	size_t count = 0;
	for (size_t i = 0; i < history_count; i++)
		count += !history[i]->seen;
	return count;
}

void notify_mark_seen(void)
{
	if (!notify_unseen())
		return;
	for (size_t i = 0; i < history_count; i++)
		history[i]->seen = true;
	changed();
}

static char *silence_flag(void)
{
	const char *home = getenv("HOME");
	return home && *home ? g_build_filename(home,
		".local/state/tamlinux/toggles/notifications-silenced", NULL) : NULL;
}

bool notify_silenced(void)
{
	return silenced;
}

void notify_silence(bool on)
{
	/* A bar preview draws the bell without a server behind it. */
	if (!view || silenced == on)
		return;
	silenced = on;
	g_autofree char *path = silence_flag();
	g_autofree char *dir = path ? g_path_get_dirname(path) : NULL;
	if (path && (on ? !tam_fs_mkdir_p(dir, 0700) || tam_fs_write_atomic(path, "", 0, 0, 0600) < 0 :
	    unlink(path) != 0 && errno != ENOENT))
		perror("tam-dock: could not save notification silencing");
	changed();
}

/* tam-notification-send's own name marks a reply to something the user just
 * did, including the notice that silencing is now on. */
static bool held(const struct notify_item *item)
{
	return silenced && item->urgency != NOTIFY_CRITICAL && strcmp(item->app, "tamlinux-action");
}

/* ---------- live notifications ---------- */

static void item_clear(struct notify_item *item)
{
	g_free(item->app);
	g_free(item->summary);
	g_free(item->body);
	g_free(item->glyph);
	g_clear_object(&item->image);
	for (size_t i = 0; i < item->action_count; i++) {
		g_free(item->actions[i].key);
		g_free(item->actions[i].label);
	}
	g_strfreev(item->exec);
}

static size_t find(uint32_t id)
{
	size_t i = 0;
	while (i < live_count && live[i]->id != id)
		i++;
	return i;
}

static void emit(const char *member, uint32_t id, const char *key, uint32_t reason)
{
	DBusMessage *signal = service.bus ? dbus_message_new_signal(PATH, NAME, member) : NULL;
	if (!signal)
		return;
	bool ok = key ?
		dbus_message_append_args(signal, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING, &key,
			DBUS_TYPE_INVALID) :
		dbus_message_append_args(signal, DBUS_TYPE_UINT32, &id, DBUS_TYPE_UINT32, &reason,
			DBUS_TYPE_INVALID);
	if (ok)
		tam_dbus_send(service.bus, signal);
	dbus_message_unref(signal);
}

static void item_close(size_t index, enum close_reason reason)
{
	struct notify_item *item = live[index];
	memmove(&live[index], &live[index + 1], (--live_count - index) * sizeof(live[0]));
	if (item->timer)
		atom_loop_timer_cancel(atom_main_loop(), item->timer);
	view->hide(item);
	if (reason == DISMISSED || reason == CLOSED)
		history_seen(item->id);
	emit("NotificationClosed", item->id, NULL, reason);
	item_clear(item);
	g_free(item);
	changed();
}

static bool item_expired(void *data)
{
	struct notify_item *item = data;
	item->timer = 0;
	size_t index = find(item->id);
	if (index < live_count)
		item_close(index, EXPIRED);
	return false;
}

static void item_schedule(struct notify_item *item)
{
	if (item->timer)
		atom_loop_timer_cancel(atom_main_loop(), item->timer);
	item->timer = item->expire_ms ? atom_loop_timer(atom_main_loop(),
		(uint64_t)item->expire_ms, item_expired, item) : 0;
}

/* Room for one more: the oldest notification makes way, a critical one only
 * for another critical one. */
static bool make_room(enum notify_urgency urgency)
{
	if (live_count < NOTIFY_LIVE_LIMIT)
		return true;
	size_t victim = 0;
	while (victim < live_count && live[victim]->urgency == NOTIFY_CRITICAL)
		victim++;
	if (victim == live_count) {
		if (urgency != NOTIFY_CRITICAL)
			return false;
		victim = 0;
	}
	item_close(victim, DROPPED);
	return true;
}

static uint32_t new_id(void)
{
	do {
		if (++last_id == 0)
			last_id = 1;
	} while (find(last_id) < live_count);
	return last_id;
}

static void item_publish(struct notify_item *next, bool replaces)
{
	size_t index = find(next->id);
	struct notify_item *item;
	history_add(next, replaces);
	if (held(next)) {
		if (index < live_count)
			item_close(index, DROPPED);
		else
			emit("NotificationClosed", next->id, NULL, DROPPED);
		item_clear(next);
		changed();
		return;
	}
	if (index < live_count) {
		item = live[index];
		next->timer = item->timer;
		next->view = item->view;
		item_clear(item);
	} else {
		if (!make_room(next->urgency)) {
			emit("NotificationClosed", next->id, NULL, DROPPED);
			item_clear(next);
			changed();
			return;
		}
		item = live[live_count++] = g_new0(struct notify_item, 1);
	}
	*item = *next;
	item_schedule(item);
	view->show(item);
	changed();
}

/* ---------- org.freedesktop.Notifications ---------- */

static void read_actions(DBusMessageIter list, struct notify_item *item)
{
	const char *key;
	while ((key = dock_bus_string(&list))) {
		dbus_message_iter_next(&list);
		const char *label = dock_bus_string(&list);
		if (!label)
			break;
		dbus_message_iter_next(&list);
		if (!strcmp(key, "default")) {
			item->default_action = true;
		} else if (*key && strlen(key) <= KEY_LIMIT &&
			   item->action_count < NOTIFY_ACTION_LIMIT) {
			char *text = clean(label, LABEL_LIMIT, 1);
			if (!*text) {
				g_free(text);
				continue;
			}
			item->actions[item->action_count++] =
				(struct notify_action){ g_strdup(key), text };
		}
	}
}

static void read_hints(DBusMessageIter hints, const char *icon, struct notify_item *item)
{
	DBusMessageIter value;
	if (dock_bus_dict(hints, "urgency", &value) &&
	    dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BYTE) {
		unsigned char level;
		dbus_message_iter_get_basic(&value, &level);
		item->urgency = level > NOTIFY_CRITICAL ? NOTIFY_CRITICAL : level;
	}
	item->transient = dock_bus_property(hints, "transient", false);
	if (dock_bus_dict(hints, "tamlinux-glyph", &value))
		item->glyph = clean(dock_bus_string(&value), GLYPH_LIMIT, 1);
	if (dock_bus_dict(hints, "tamlinux-exec-argv", &value))
		item->exec = exec_words(dock_bus_string(&value));
	/* The order the specification gives. */
	if (dock_bus_dict(hints, "image-data", &value) || dock_bus_dict(hints, "image_data", &value))
		item->image = image_data(&value);
	if (!item->image && (dock_bus_dict(hints, "image-path", &value) ||
	    dock_bus_dict(hints, "image_path", &value)))
		item->image = image_file(dock_bus_string(&value));
	if (!item->image)
		item->image = image_file(icon);
	if (!item->image && dock_bus_dict(hints, "icon_data", &value))
		item->image = image_data(&value);
}

static void reply_send(DBusMessage *reply)
{
	if (reply && service.bus)
		tam_dbus_send(service.bus, reply);
	if (reply)
		dbus_message_unref(reply);
}

/* The reply goes out before any signal about the new id. */
static void on_notify(DBusMessage *call)
{
	DBusMessageIter args, actions, hints;
	const char *app, *icon, *summary, *body;
	dbus_uint32_t replaces = 0;
	dbus_int32_t timeout = -1;
	dbus_message_iter_init(call, &args);
	app = dock_bus_string(&args);
	dbus_message_iter_next(&args);
	next_int(&args, DBUS_TYPE_UINT32, &replaces);
	icon = dock_bus_string(&args);
	dbus_message_iter_next(&args);
	summary = dock_bus_string(&args);
	dbus_message_iter_next(&args);
	body = dock_bus_string(&args);
	dbus_message_iter_next(&args);
	dbus_message_iter_recurse(&args, &actions);
	dbus_message_iter_next(&args);
	dbus_message_iter_recurse(&args, &hints);
	dbus_message_iter_next(&args);
	dbus_message_iter_get_basic(&args, &timeout);

	struct notify_item item = {
		.id = replaces ? replaces : new_id(),
		.urgency = NOTIFY_NORMAL,
		.app = clean(app, APP_LIMIT, 1),
		.summary = clean(summary, SUMMARY_LIMIT, 1),
		.body = clean(body, BODY_LIMIT, BODY_LINES),
	};
	read_actions(actions, &item);
	read_hints(hints, icon, &item);
	if (timeout < 0)
		item.expire_ms = item.urgency == NOTIFY_CRITICAL ? 0 :
			item.urgency == NOTIFY_LOW ? LOW_MS : NORMAL_MS;
	else
		item.expire_ms = MIN(timeout, EXPIRE_MAX_MS);

	DBusMessage *reply = dbus_message_new_method_return(call);
	dbus_uint32_t id = item.id;
	if (reply)
		dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
	reply_send(reply);
	item_publish(&item, replaces != 0);
}

static DBusMessage *capabilities(DBusMessage *call)
{
	const char *names[] = { "actions", "body", "icon-static", "persistence" };
	const char **list = names;
	DBusMessage *reply = dbus_message_new_method_return(call);
	if (reply)
		dbus_message_append_args(reply, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &list,
			(int)G_N_ELEMENTS(names), DBUS_TYPE_INVALID);
	return reply;
}

static DBusMessage *information(DBusMessage *call)
{
	const char *name = "tam-dock", *vendor = "Tamlinux", *version = DOCK_VERSION, *spec = "1.2";
	DBusMessage *reply = dbus_message_new_method_return(call);
	if (reply)
		dbus_message_append_args(reply, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &vendor,
			DBUS_TYPE_STRING, &version, DBUS_TYPE_STRING, &spec, DBUS_TYPE_INVALID);
	return reply;
}

static DBusMessage *introspection(DBusMessage *call)
{
	const char *xml =
		"<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
		"\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
		"<node><interface name='" NAME "'>"
		"<method name='Notify'><arg type='s' direction='in'/><arg type='u' direction='in'/>"
		"<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/>"
		"<arg type='as' direction='in'/><arg type='a{sv}' direction='in'/>"
		"<arg type='i' direction='in'/><arg type='u' direction='out'/></method>"
		"<method name='CloseNotification'><arg type='u' direction='in'/></method>"
		"<method name='GetCapabilities'><arg type='as' direction='out'/></method>"
		"<method name='GetServerInformation'><arg type='s' direction='out'/>"
		"<arg type='s' direction='out'/><arg type='s' direction='out'/>"
		"<arg type='s' direction='out'/></method>"
		"<signal name='NotificationClosed'><arg type='u'/><arg type='u'/></signal>"
		"<signal name='ActionInvoked'><arg type='u'/><arg type='s'/></signal>"
		"</interface></node>";
	DBusMessage *reply = dbus_message_new_method_return(call);
	if (reply)
		dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
	return reply;
}

static bool on_method(DBusMessage *call, void *data)
{
	(void)data;
	if (dbus_message_is_method_call(call, DBUS_INTERFACE_INTROSPECTABLE, "Introspect")) {
		reply_send(introspection(call));
		return true;
	}
	const char *interface = dbus_message_get_interface(call);
	if (interface && strcmp(interface, NAME))
		return false;
	const char *member = dbus_message_get_member(call);
	const char *signature = !strcmp(member, "Notify") ? "susssasa{sv}i" :
		!strcmp(member, "CloseNotification") ? "u" :
		!strcmp(member, "GetCapabilities") || !strcmp(member, "GetServerInformation") ? "" : NULL;
	if (!signature)
		return false;
	if (!dbus_message_has_signature(call, signature)) {
		reply_send(dbus_message_new_error(call, DBUS_ERROR_INVALID_ARGS, "unexpected arguments"));
	} else if (!strcmp(member, "Notify")) {
		on_notify(call);
	} else if (!strcmp(member, "CloseNotification")) {
		dbus_uint32_t id = 0;
		dbus_message_get_args(call, NULL, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
		reply_send(dbus_message_new_method_return(call));
		size_t index = find(id);
		if (index < live_count)
			item_close(index, CLOSED);
	} else {
		reply_send(!strcmp(member, "GetCapabilities") ? capabilities(call) : information(call));
	}
	return true;
}

/* ---------- the bus name ---------- */

static void on_requested(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	/* Ownership itself arrives through on_owner. */
	(void)reply;
	(void)data;
	if (status != TAM_DBUS_OK && status != TAM_DBUS_DISCONNECTED)
		fputs("tam-dock: could not request " NAME "\n", stderr);
}

/* Take the name when it is free and never from another owner. The watch
 * reports the present owner first and every change after that. */
static void on_owner(const char *owner, void *data)
{
	(void)data;
	const char *self = service.bus ? tam_dbus_unique_name(service.bus) : NULL;
	active = *owner && self && !strcmp(owner, self);
	if (active) {
		reported = false;
		return;
	}
	if (*owner) {
		if (!reported)
			fprintf(stderr, "tam-dock: %s already owns " NAME "\n", owner);
		reported = true;
		return;
	}
	if (!service.bus) {
		/* Disconnected: the export went with the connection. */
		object = 0;
		return;
	}
	DBusMessage *call = dbus_message_new_method_call(DBUS_SERVICE_DBUS, DBUS_PATH_DBUS,
		DBUS_INTERFACE_DBUS, "RequestName");
	const char *name = NAME;
	dbus_uint32_t flags = DBUS_NAME_FLAG_DO_NOT_QUEUE;
	if (call && !dbus_message_append_args(call, DBUS_TYPE_STRING, &name,
	    DBUS_TYPE_UINT32, &flags, DBUS_TYPE_INVALID)) {
		dbus_message_unref(call);
		return;
	}
	if (!object)
		object = tam_dbus_export_async(service.bus, PATH, on_method, NULL);
	dock_bus_send(service.bus, call, DBUS_SERVICE_DBUS, "u", 5000, on_requested, NULL);
}

void notify_start(const struct notify_view *with, void (*on_change)(void))
{
	const char *offline = getenv("TAMLINUX_NOTIFICATIONS_OFFLINE");
	view = with;
	changed = on_change;
	g_autofree char *flag = silence_flag();
	silenced = flag && access(flag, F_OK) == 0;
	if (offline && !strcmp(offline, "1"))
		return;
	dock_bus_start(&service, DBUS_BUS_SESSION, NAME, on_owner, NULL);
}

void notify_stop(void)
{
	if (!view)
		return;
	while (live_count)
		item_close(live_count - 1, DROPPED);
	if (service.bus || service.retry)
		dock_bus_stop(&service);
	object = 0;
	active = false;
	while (history_count)
		history_drop(history_count - 1);
	view = NULL;
}

bool notify_active(void)
{
	return active;
}

size_t notify_count(void)
{
	return live_count;
}

struct notify_item *notify_at(size_t index)
{
	return index < live_count ? live[index] : NULL;
}

/* ---------- user actions ---------- */

/* In a tam-pane session tam-app gives the program its own scope. */
static void run_words(char *const *words)
{
	size_t count = g_strv_length((char **)words);
	const char **argv = g_new0(const char *, count + 3);
	argv[0] = "tam-app";
	argv[1] = "--";
	for (size_t i = 0; i < count; i++)
		argv[i + 2] = words[i];
	if (tam_spawn_detached(getenv("TAM_PANE_SOCKET") ? argv : argv + 2) != 0)
		perror("tam-dock: notification action");
	g_free(argv);
}

void notify_invoke(uint32_t id, const char *key)
{
	size_t index = find(id);
	if (index == live_count)
		return;
	struct notify_item *item = live[index];
	if (key)
		emit("ActionInvoked", id, key, 0);
	else if (item->exec)
		run_words(item->exec);
	else if (item->default_action)
		emit("ActionInvoked", id, "default", 0);
	item_close(index, DISMISSED);
}

void notify_dismiss(uint32_t id)
{
	size_t index = find(id);
	if (index < live_count)
		item_close(index, DISMISSED);
}

bool notify_command(int argc, const char *const *argv, char *reply, size_t size)
{
	const char *method = argc >= 1 ? argv[0] : "";
	const char *answer = "ok";
	if (argc == 1 && !strcmp(method, "ping")) {
		answer = active ? "ok" : "unknown";
	} else if (argc == 1 && !strcmp(method, "dismissOne")) {
		if (live_count)
			item_close(live_count - 1, DISMISSED);
	} else if (argc == 1 && !strcmp(method, "dismissAll")) {
		while (live_count)
			item_close(live_count - 1, DISMISSED);
	} else if (argc == 2 && !strcmp(method, "dismiss")) {
		size_t i = live_count;
		while (i-- > 0)
			if (!strcmp(live[i]->summary, argv[1]))
				item_close(i, DISMISSED);
	} else if (argc == 1 && (!strcmp(method, "dndState") || !strcmp(method, "isDnd"))) {
		answer = silenced ? "on" : "off";
	} else if ((argc == 1 && !strcmp(method, "toggleDnd")) || (argc == 2 &&
		   !strcmp(method, "setDnd") && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off")))) {
		notify_silence(argc == 1 ? !silenced : !strcmp(argv[1], "on"));
		answer = silenced ? "on" : "off";
	} else {
		answer = "unknown";
	}
	g_strlcpy(reply, answer, size);
	return true;
}
