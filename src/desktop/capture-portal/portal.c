/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "image.h"
#include "stream.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pipewire/pipewire.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>

#define DESKTOP "/org/freedesktop/portal/desktop"
#define FRONTEND "org.freedesktop.portal.Desktop"
#define BACKEND "org.freedesktop.impl.portal.desktop.tamlinux"
#define CAST "org.freedesktop.impl.portal.ScreenCast"
#define SHOT "org.freedesktop.impl.portal.Screenshot"
#define MAX_SESSIONS 12
#define MAX_IMAGES 16
#define FAILED 2U
#define CANCELLED 1U

struct portal;

struct session {
	struct portal *portal;
	sd_bus_slot *slot;
	char *sender, *path, *app;
	uint32_t types, cursor;
	bool selected;
	struct capture_source source;
	struct capture_frame *frame;
	struct portal_stream *stream;
};

enum operation { SHARE, SCREENSHOT, COLOR, FILE_PICK };
enum phase { CHOOSING, SELECTING_REGION, CAPTURING };

struct request {
	sd_bus_message *call;
	sd_bus_slot *slot;
	enum operation operation;
	enum phase phase;
	struct session *session;
	struct capture_source sources[PORTAL_MAX_SOURCES];
	size_t source_count;
	struct portal_image images[MAX_IMAGES];
	size_t image_count;
	int32_t x, y;
	uint32_t width, height;
	pid_t child;
	int output;
	uint64_t deadline;
	bool interactive;
};

struct portal {
	struct capture_display *display;
	struct pw_loop *loop;
	sd_bus *bus;
	sd_bus_slot *owner_match;
	struct request request;
	struct session sessions[MAX_SESSIONS];
	int lock_fd;
	char lock_buffer[4096];
	size_t lock_length;
	bool unlocked;
	char directory[PATH_MAX];
	char picker[PATH_MAX];
	char region[PATH_MAX];
	unsigned screenshots;
};

static volatile sig_atomic_t done;

static void quit(int signal_number)
{
	(void)signal_number;
	done = 1;
}

static uint64_t now_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static int reply(sd_bus_message *call, uint32_t response)
{
	return sd_bus_reply_method_return(call, "ua{sv}", response, 0);
}

static bool frontend_only(sd_bus_message *message)
{
	sd_bus_message *owner = NULL;
	const char *name = NULL;
	int status = sd_bus_call_method(sd_bus_message_get_bus(message), "org.freedesktop.DBus",
		"/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
		NULL, &owner, "s", FRONTEND);
	bool allowed = status >= 0 && sd_bus_message_read(owner, "s", &name) > 0 &&
		!strcmp(name, sd_bus_message_get_sender(message));
	sd_bus_message_unref(owner);
	return allowed;
}

static void clear_session(struct session *session, bool notify)
{
	if (notify && session->path)
		sd_bus_emit_signal(session->portal->bus, session->path,
			"org.freedesktop.impl.portal.Session", "Closed", "");
	portal_stream_destroy(session->stream);
	capture_end(session->frame);
	sd_bus_slot_unref(session->slot);
	free(session->path);
	free(session->sender);
	free(session->app);
	memset(session, 0, sizeof(*session));
}

static void clear_request(struct request *request)
{
	if (request->child > 0) {
		kill(request->child, SIGKILL);
		while (waitpid(request->child, NULL, 0) < 0 && errno == EINTR)
			;
	}
	if (request->output >= 0)
		close(request->output);
	for (size_t i = 0; i < request->image_count; i++)
		capture_end(request->images[i].frame);
	sd_bus_slot_unref(request->slot);
	sd_bus_message_unref(request->call);
	memset(request, 0, sizeof(*request));
	request->output = -1;
}

static void finish_request(struct request *request, uint32_t result)
{
	if (!request->call)
		return;
	if (request->session && !request->session->frame) {
		portal_stream_destroy(request->session->stream);
		request->session->stream = NULL;
	}
	reply(request->call, result);
	clear_request(request);
}

static int close_session(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	struct session *session = data;
	if (strcmp(session->sender, sd_bus_message_get_sender(message)))
		return -EACCES;
	int result = sd_bus_reply_method_return(message, "");
	if (session->portal->request.session == session)
		finish_request(&session->portal->request, CANCELLED);
	clear_session(session, false);
	return result;
}

static int close_request(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	struct request *request = data;
	if (strcmp(sd_bus_message_get_sender(request->call), sd_bus_message_get_sender(message)))
		return -EACCES;
	int result = sd_bus_reply_method_return(message, "");
	finish_request(request, CANCELLED);
	return result;
}

static const sd_bus_vtable request_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("Close", "", "", close_request, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_VTABLE_END,
};
static const sd_bus_vtable session_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("Close", "", "", close_session, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_SIGNAL("Closed", "", 0),
	SD_BUS_VTABLE_END,
};

static struct session *find_session(struct portal *portal, const char *path,
	sd_bus_message *message, const char *app)
{
	for (size_t i = 0; i < MAX_SESSIONS; i++) {
		struct session *session = &portal->sessions[i];
		if (session->path && !strcmp(session->path, path) &&
		    !strcmp(session->sender, sd_bus_message_get_sender(message)) &&
		    !strcmp(session->app, app))
			return session;
	}
	return NULL;
}

static int create_session(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	struct portal *portal = data;
	const char *handle, *path, *app;
	if (!frontend_only(message))
		return -EACCES;
	if (sd_bus_message_read(message, "oos", &handle, &path, &app) < 0)
		return -EINVAL;
	for (size_t i = 0; i < MAX_SESSIONS; ++i) {
		struct session *session = &portal->sessions[i];
		if (session->path)
			continue;
		session->portal = portal;
		session->path = strdup(path);
		session->app = strdup(app);
		session->sender = strdup(sd_bus_message_get_sender(message));
		if (!session->path || !session->app || !session->sender ||
		    sd_bus_add_object_vtable(portal->bus, &session->slot, path,
			"org.freedesktop.impl.portal.Session", session_vtable, session) < 0) {
			clear_session(session, false);
			break;
		}
		return reply(message, 0);
	}
	return reply(message, FAILED);
}

struct options {
	uint32_t types, cursor;
	int interactive;
};

static int read_options(sd_bus_message *message, struct options *options)
{
	int status = sd_bus_message_enter_container(message, 'a', "{sv}");
	if (status < 0)
		return status;
	while ((status = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
		const char *key;
		if (sd_bus_message_read(message, "s", &key) < 0)
			return -EINVAL;
		if (!strcmp(key, "types"))
			status = sd_bus_message_read(message, "v", "u", &options->types);
		else if (!strcmp(key, "cursor_mode"))
			status = sd_bus_message_read(message, "v", "u", &options->cursor);
		else if (!strcmp(key, "interactive"))
			status = sd_bus_message_read(message, "v", "b", &options->interactive);
		else
			status = sd_bus_message_skip(message, "v");
		if (status < 0 || sd_bus_message_exit_container(message) < 0)
			return -EINVAL;
	}
	return status < 0 ? status : sd_bus_message_exit_container(message);
}

static int select_sources(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	const char *handle, *path, *app;
	if (!frontend_only(message))
		return -EACCES;
	if (sd_bus_message_read(message, "oos", &handle, &path, &app) < 0)
		return -EINVAL;
	struct session *session = find_session(data, path, message, app);
	struct options options = {.types = PORTAL_MONITOR, .cursor = 1};
	if (read_options(message, &options) < 0)
		return -EINVAL;
	if (!session || session->selected || !(options.types & (PORTAL_MONITOR | PORTAL_WINDOW)) ||
	    (options.cursor != 1 && options.cursor != 2))
		return reply(message, FAILED);
	session->selected = true;
	session->types = options.types;
	session->cursor = options.cursor;
	return reply(message, 0);
}

static bool start_child(struct request *request, char *const argv[])
{
	int descriptors[2];
	if (pipe2(descriptors, O_CLOEXEC | O_NONBLOCK) < 0)
		return false;
	posix_spawn_file_actions_t actions;
	int status = posix_spawn_file_actions_init(&actions);
	if (status == 0) {
		status = posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDOUT_FILENO);
		if (status == 0)
			status = posix_spawn(&request->child, argv[0], &actions, NULL, argv, environ);
		posix_spawn_file_actions_destroy(&actions);
	}
	close(descriptors[1]);
	if (status != 0) {
		close(descriptors[0]);
		request->child = 0;
		return false;
	}
	request->output = descriptors[0];
	return true;
}

static int begin_request(struct portal *portal, sd_bus_message *message,
	const char *handle, const char *app, enum operation operation,
	struct session *session, bool interactive)
{
	struct request *request = &portal->request;
	if (request->call || !portal->unlocked)
		return reply(message, FAILED);
	request->operation = operation;
	request->session = session;
	request->interactive = interactive;
	request->deadline = now_ms() + 90000;
	request->call = sd_bus_message_ref(message);
	if (sd_bus_add_object_vtable(portal->bus, &request->slot, handle,
		"org.freedesktop.impl.portal.Request", request_vtable, request) < 0)
		goto fail;

	char *argv[PORTAL_MAX_SOURCES + 4] = {portal->picker, "share", (char *)app};
	if (operation == SHARE) {
		request->source_count = capture_display_sources(portal->display, request->sources,
			PORTAL_MAX_SOURCES, session->types);
		if (!request->source_count)
			goto fail;
		for (size_t i = 0; i < request->source_count; i++)
			argv[i + 3] = request->sources[i].label;
	} else {
		argv[1] = operation == COLOR ? "color" : "screenshot";
		argv[3] = operation == COLOR ? "a screen pixel" :
			(interactive ? "a region of the desktop" : "the desktop");
	}
	if (start_child(request, argv))
		return 1;
fail:
	finish_request(request, FAILED);
	return 1;
}

static int start_share(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	const char *handle, *path, *app, *parent;
	if (!frontend_only(message))
		return -EACCES;
	if (sd_bus_message_read(message, "ooss", &handle, &path, &app, &parent) < 0)
		return -EINVAL;
	struct session *session = find_session(data, path, message, app);
	if (!session || !session->selected || session->frame)
		return reply(message, FAILED);
	return begin_request(data, message, handle, app, SHARE, session, false);
}

static int take_picture(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	const char *handle, *app, *parent;
	if (!frontend_only(message))
		return -EACCES;
	if (sd_bus_message_read(message, "oss", &handle, &app, &parent) < 0)
		return -EINVAL;
	struct options options = {0};
	if (read_options(message, &options) < 0)
		return -EINVAL;
	return begin_request(data, message, handle, app, SCREENSHOT, NULL, options.interactive);
}

static int pick_color(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	const char *handle, *app, *parent;
	if (!frontend_only(message))
		return -EACCES;
	if (sd_bus_message_read(message, "oss", &handle, &app, &parent) < 0)
		return -EINVAL;
	return begin_request(data, message, handle, app, COLOR, NULL, true);
}

static const uint32_t source_types = 3, cursor_modes = 3, cast_version = 4, shot_version = 2;

static int property(sd_bus *bus, const char *path, const char *interface,
	const char *key, sd_bus_message *reply_message, void *data, sd_bus_error *error)
{
	(void)bus; (void)path; (void)data; (void)error;
	uint32_t value = !strcmp(key, "AvailableSourceTypes") ? source_types :
		!strcmp(key, "AvailableCursorModes") ? cursor_modes :
		!strcmp(interface, CAST) ? cast_version : !strcmp(interface, SHOT) ? shot_version : 1U;
	return sd_bus_message_append(reply_message, "u", value);
}

static const sd_bus_vtable cast_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("CreateSession", "oosa{sv}", "ua{sv}", create_session, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("SelectSources", "oosa{sv}", "ua{sv}", select_sources, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("Start", "oossa{sv}", "ua{sv}", start_share, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("AvailableSourceTypes", "u", property, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("AvailableCursorModes", "u", property, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("version", "u", property, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_VTABLE_END,
};

static const sd_bus_vtable shot_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("Screenshot", "ossa{sv}", "ua{sv}", take_picture, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("PickColor", "ossa{sv}", "ua{sv}", pick_color, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("version", "u", property, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_VTABLE_END,
};

#include "desktop.inc"

static bool start_images(struct portal *portal)
{
	struct request *request = &portal->request;
	struct capture_source outputs[MAX_IMAGES + 1];
	size_t count = capture_display_sources(portal->display, outputs, MAX_IMAGES + 1,
		PORTAL_MONITOR);
	if (!count || count > MAX_IMAGES)
		return false;
	int64_t left = INT32_MAX, top = INT32_MAX, right = INT32_MIN, bottom = INT32_MIN;
	for (size_t i = 0; i < count; ++i) {
		struct capture_source *source = &outputs[i];
		int64_t end_x = (int64_t)source->x + source->width;
		int64_t end_y = (int64_t)source->y + source->height;
		if (source->x < left)
			left = source->x;
		if (source->y < top)
			top = source->y;
		if (end_x > right)
			right = end_x;
		if (end_y > bottom)
			bottom = end_y;
		if (request->width &&
		    (end_x <= request->x || end_y <= request->y ||
		    source->x >= (int64_t)request->x + request->width ||
		    source->y >= (int64_t)request->y + request->height))
			continue;
		struct capture_frame *frame = capture_display_start(portal->display, source->id, false);
		if (!frame)
			return false;
		request->images[request->image_count++] = (struct portal_image){frame, *source};
	}
	if (!request->width) {
		if (right - left > UINT32_MAX || bottom - top > UINT32_MAX)
			return false;
		request->x = (int32_t)left;
		request->y = (int32_t)top;
		request->width = (uint32_t)(right - left);
		request->height = (uint32_t)(bottom - top);
	}
	return request->image_count != 0;
}

static void child_result(struct portal *portal)
{
	struct request *request = &portal->request;
	int status;
	pid_t pid = waitpid(request->child, &status, WNOHANG);
	if (!pid || (pid < 0 && errno == EINTR))
		return;
	request->child = 0;
	char line[4097];
	ssize_t count = read(request->output, line, sizeof(line) - 1);
	close(request->output);
	request->output = -1;
	if (pid < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || count <= 0) {
		finish_request(request, pid > 0 && WIFEXITED(status) &&
			WEXITSTATUS(status) == 1 ? CANCELLED : FAILED);
		return;
	}
	line[count] = 0;
	if (request->operation == FILE_PICK) { file_reply(request, line, (size_t)count); return; }
	if (request->phase == CHOOSING) {
		char *end;
		long index = strtol(line, &end, 10);
		if (end == line || strcmp(end, "\n") || index < 0)
			goto failed;
		if (request->operation == SHARE) {
			if ((size_t)index >= request->source_count)
				goto failed;
			struct capture_source source = request->sources[index];
			struct capture_frame *frame = capture_display_start(portal->display,
				source.id, request->session->cursor == 2);
			if (!frame)
				goto failed;
			request->images[request->image_count++] = (struct portal_image){frame, source};
		} else if (request->interactive) {
			char *argv[] = {portal->region, "--portal",
				request->operation == COLOR ? "-p" : NULL, NULL};
			request->phase = SELECTING_REGION;
			if (!start_child(request, argv))
				goto failed;
			return;
		} else if (!start_images(portal)) {
			goto failed;
		}
	} else {
		int x, y, width, height, consumed = 0;
		if (sscanf(line, "%d %d %d %d%n", &x, &y, &width, &height, &consumed) != 4 ||
		    strcmp(line + consumed, "\n") || width <= 0 || height <= 0)
			goto failed;
		request->x = x;
		request->y = y;
		request->width = (uint32_t)width;
		request->height = (uint32_t)height;
		if (!start_images(portal))
			goto failed;
	}
	request->phase = CAPTURING;
	request->deadline = now_ms() + 8000;
	return;
failed:
	finish_request(request, FAILED);
}

static bool copy_frame(struct portal_stream *stream, struct capture_frame *frame)
{
	uint8_t *allocation;
	uint32_t width, height, stride;
	const void *pixels = upright_pixels(frame, &allocation, &width, &height, &stride);
	bool success = pixels && portal_stream_frame(stream, pixels, width, height, stride);
	free(allocation);
	return success;
}

static void share_result(struct portal *portal)
{
	struct request *request = &portal->request;
	struct session *session = request->session;
	struct capture_frame *frame = request->images[0].frame;
	if (!session->stream) {
		uint8_t *allocation;
		uint32_t width, height, stride;
		const void *pixels = upright_pixels(frame, &allocation, &width, &height, &stride);
		if (pixels)
			session->stream = portal_stream_create(portal->loop, width, height);
		bool sent = session->stream && portal_stream_frame(session->stream, pixels,
			width, height, stride);
		free(allocation);
		if (!sent)
			goto failed;
	}
	if (portal_stream_failed(session->stream))
		goto failed;
	uint32_t node = portal_stream_node(session->stream);
	if (node == PW_ID_ANY)
		return;
	session->source = request->images[0].source;
	int result;
	if (session->source.type == PORTAL_MONITOR) {
		result = sd_bus_reply_method_return(request->call, "ua{sv}", 0U, 2,
			"streams", "a(ua{sv})", 1, node, 3,
			"source_type", "u", session->source.type,
			"position", "(ii)", session->source.x, session->source.y,
			"size", "(ii)", session->source.width, session->source.height,
			"persist_mode", "u", 0U);
	} else {
		result = sd_bus_reply_method_return(request->call, "ua{sv}", 0U, 2,
			"streams", "a(ua{sv})", 1, node, 1, "source_type", "u", session->source.type,
			"persist_mode", "u", 0U);
	}
	if (result < 0)
		goto failed;
	session->frame = frame;
	request->images[0].frame = NULL;
	clear_request(request);
	return;
failed:
	finish_request(request, FAILED);
	clear_session(session, true);
}

static bool path_uri(char *uri, size_t size, const char *path)
{
	if (size < 8)
		return false;
	memcpy(uri, "file://", 7);
	size_t offset = 7;
	const char *hex = "0123456789ABCDEF";
	for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
		bool plain = (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') ||
			(*p >= 'a' && *p <= 'z') || strchr("-._~/", *p);
		if (offset + (plain ? 1U : 3U) >= size)
			return false;
		if (plain) {
			uri[offset++] = (char)*p;
		} else {
			uri[offset++] = '%';
			uri[offset++] = hex[*p >> 4];
			uri[offset++] = hex[*p & 15];
		}
	}
	uri[offset] = 0;
	return true;
}

static void screenshot_result(struct portal *portal)
{
	struct request *request = &portal->request;
	if (portal->screenshots >= 32) {
		finish_request(request, FAILED);
		return;
	}
	char path[PATH_MAX], uri[PATH_MAX * 3];
	if (snprintf(path, sizeof(path), "%s/picture-XXXXXX", portal->directory) >=
	    (int)sizeof(path)) {
		finish_request(request, FAILED);
		return;
	}
	int fd = mkostemp(path, O_CLOEXEC);
	FILE *file = fd < 0 ? NULL : fdopen(fd, "wb");
	bool success = file && write_screenshot(file, request->images, request->image_count,
		request->x, request->y, request->width, request->height);
	if (file) {
		if (fclose(file))
			success = false;
	} else if (fd >= 0) {
		close(fd);
	}
	if (!success || !path_uri(uri, sizeof(uri), path) ||
	    sd_bus_reply_method_return(request->call, "ua{sv}", 0U, 1, "uri", "s", uri) < 0) {
		if (fd >= 0)
			unlink(path);
		finish_request(request, FAILED);
		return;
	}
	portal->screenshots++;
	clear_request(request);
}

static void handle_capture(struct portal *portal)
{
	struct request *request = &portal->request;
	if (request->call && (!portal->unlocked || now_ms() > request->deadline)) {
		struct session *session = request->session;
		finish_request(request, FAILED);
		if (session)
			clear_session(session, true);
	}
	if (request->child)
		child_result(portal);
	if (request->call && request->phase == CAPTURING) {
		for (size_t i = 0; i < request->image_count; i++) {
			enum capture_status status = capture_status(request->images[i].frame);
			if (status == CAPTURE_FAILED) {
				struct session *session = request->session;
				finish_request(request, FAILED);
				if (session)
					clear_session(session, true);
				break;
			}
			if (status == CAPTURE_PENDING)
				goto streams;
		}
		if (request->call && request->operation == SHARE) {
			share_result(portal);
		} else if (request->call && request->operation == SCREENSHOT) {
			screenshot_result(portal);
		} else if (request->call) {
			double color[3];
			for (size_t i = 0; i < request->image_count; ++i)
				if (sample_color(&request->images[i], request->x, request->y, color)) {
					sd_bus_reply_method_return(request->call, "ua{sv}",
						0U, 1, "color", "(ddd)", color[0], color[1], color[2]);
					clear_request(request);
					break;
				}
			finish_request(request, FAILED);
		}
	}
streams:
	for (size_t i = 0; i < MAX_SESSIONS; ++i) {
		struct session *session = &portal->sessions[i];
		if (!session->frame)
			continue;
		enum capture_status status = capture_status(session->frame);
		if (!portal->unlocked || portal_stream_failed(session->stream) ||
		    status == CAPTURE_FAILED ||
		    (status == CAPTURE_READY && (!copy_frame(session->stream, session->frame) ||
		    !capture_next(session->frame))))
			clear_session(session, true);
	}
}

static int owner_changed(sd_bus_message *message, void *data, sd_bus_error *error)
{
	(void)error;
	struct portal *portal = data;
	const char *name, *previous, *current;
	if (sd_bus_message_read(message, "sss", &name, &previous, &current) < 0 ||
	    strcmp(name, FRONTEND) || !previous[0])
		return 0;
	clear_request(&portal->request);
	for (size_t i = 0; i < MAX_SESSIONS; i++)
		clear_session(&portal->sessions[i], false);
	return 0;
}

static int lock_socket(void)
{
	const char *path = getenv("TAM_PANE_SOCKET");
	struct sockaddr_un address = {.sun_family = AF_UNIX};
	if (!path || path[0] != '/' || strlen(path) >= sizeof(address.sun_path))
		return -1;
	strcpy(address.sun_path, path);
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	static const char command[] = "subscribe session.lock session.unlock\nlock_state\n";
	if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
	    send(fd, command, sizeof(command) - 1, MSG_NOSIGNAL) != sizeof(command) - 1) {
		close(fd);
		return -1;
	}
	return fd;
}

static bool lock_events(struct portal *portal)
{
	char *buffer = portal->lock_buffer;
	ssize_t count = read(portal->lock_fd, buffer + portal->lock_length,
		sizeof(portal->lock_buffer) - portal->lock_length - 1);
	if (count < 0 && (errno == EAGAIN || errno == EINTR))
		return true;
	if (count <= 0)
		return false;
	portal->lock_length += (size_t)count;
	buffer[portal->lock_length] = 0;
	char *line = buffer;
	for (char *end; (end = strchr(line, '\n')); line = end + 1) {
		*end = 0;
		if (!strcmp(line, "event\tsession.lock\tlocked=1")) {
			portal->unlocked = false;
			handle_capture(portal);
		} else if (!strcmp(line, "event\tsession.unlock\tlocked=0") ||
			   !strncmp(line, "lock\tlocked=0\t", 14)) {
			portal->unlocked = true;
		}
	}
	size_t remaining = portal->lock_length - (size_t)(line - buffer);
	if (remaining >= sizeof(portal->lock_buffer) - 1)
		return false;
	memmove(buffer, line, remaining);
	portal->lock_length = remaining;
	return true;
}

static int run(struct portal *portal)
{
	struct wl_display *wayland = capture_display_wayland(portal->display);
	while (!done) {
		refresh_theme(portal->bus);
		int pending = sd_bus_process(portal->bus, NULL);
		if (pending < 0)
			return -1;
		while (wl_display_prepare_read(wayland) < 0)
			if (wl_display_dispatch_pending(wayland) < 0)
				return -1;
		short wayland_events = POLLIN;
		if (wl_display_flush(wayland) < 0) {
			if (errno != EAGAIN) {
				wl_display_cancel_read(wayland);
				return -1;
			}
			wayland_events |= POLLOUT;
		}
		int bus_events = sd_bus_get_events(portal->bus);
		struct pollfd fds[] = {
			{wl_display_get_fd(wayland), wayland_events, 0},
			{sd_bus_get_fd(portal->bus), (short)bus_events, 0},
			{pw_loop_get_fd(portal->loop), POLLIN, 0},
			{portal->lock_fd, POLLIN, 0},
		};
		int timeout = 1500;
		if (portal->request.call) {
			uint64_t now = now_ms();
			uint64_t remaining = portal->request.deadline > now ?
				portal->request.deadline - now : 0;
			timeout = remaining > INT_MAX ? INT_MAX : (int)remaining;
			if (portal->request.child && timeout > 35)
				timeout = 35;
		}
		int ready = bus_events < 0 ? -1 : poll(fds, 4, pending > 0 ? 0 : timeout);
		if (ready > 0 && fds[0].revents & POLLIN) {
			if (wl_display_read_events(wayland) < 0)
				return -1;
		} else {
			wl_display_cancel_read(wayland);
		}
		if (ready < 0) {
			if (bus_events >= 0 && errno == EINTR)
				continue;
			return -1;
		}
		for (size_t i = 0; i < 4; i++)
			if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
				return -1;
		if (fds[3].revents & POLLIN && !lock_events(portal))
			return -1;
		if (wl_display_dispatch_pending(wayland) < 0 ||
		    pw_loop_iterate(portal->loop, 0) < 0)
			return -1;
		for (int budget = 0; budget < 32; budget++) {
			int status = sd_bus_process(portal->bus, NULL);
			if (status < 0)
				return -1;
			if (!status)
				break;
		}
		handle_capture(portal);
	}
	return 0;
}

static void clear_directory(struct portal *portal)
{
	DIR *directory = opendir(portal->directory);
	if (!directory)
		return;
	struct dirent *entry;
	while ((entry = readdir(directory)))
		if (!strncmp(entry->d_name, "picture-", 8))
			unlinkat(dirfd(directory), entry->d_name, 0);
	closedir(directory);
	rmdir(portal->directory);
}

int main(void)
{
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (!runtime || runtime[0] != '/' || !getenv("WAYLAND_SOCKET"))
		return 1;
	struct portal *portal = calloc(1, sizeof(*portal));
	if (!portal)
		return 1;
	portal->request.output = -1;
	portal->lock_fd = -1;
	ssize_t length = readlink("/proc/self/exe", portal->picker, sizeof(portal->picker) - 1);
	if (length <= 0)
		goto early;
	char *slash = strrchr(portal->picker, '/');
	static const char suffix[] = "/tam-capture-portal-picker";
	if (!slash || (size_t)(slash - portal->picker) + sizeof(suffix) > sizeof(portal->picker))
		goto early;
	strcpy(slash, "/tam-pick");
	strcpy(portal->region, portal->picker);
	strcpy(slash, suffix);
	if (snprintf(portal->directory, sizeof(portal->directory), "%s/tam-portal-XXXXXX", runtime) >=
	    (int)sizeof(portal->directory) || !mkdtemp(portal->directory))
		goto early;

	int result = 1;
	pw_init(NULL, NULL);
	struct pw_main_loop *loop = pw_main_loop_new(NULL);
	portal->display = capture_display_open();
	unsetenv("WAYLAND_SOCKET");
	portal->lock_fd = lock_socket();
	if (!loop || !portal->display || portal->lock_fd < 0)
		goto cleanup;
	portal->loop = pw_main_loop_get_loop(loop);
	pw_loop_enter(portal->loop);
	signal(SIGTERM, quit);
	signal(SIGINT, quit);
	if (sd_bus_open_user(&portal->bus) < 0 ||
	    sd_bus_add_object_vtable(portal->bus, NULL, DESKTOP, CAST, cast_vtable, portal) < 0 ||
	    sd_bus_add_object_vtable(portal->bus, NULL, DESKTOP, SHOT, shot_vtable, portal) < 0 ||
	    sd_bus_add_object_vtable(portal->bus, NULL, DESKTOP, FILES, files_vtable, portal) < 0 ||
	    sd_bus_add_object_vtable(portal->bus, NULL, DESKTOP, SETTINGS, settings_vtable, portal) < 0 ||
	    sd_bus_match_signal(portal->bus, &portal->owner_match, "org.freedesktop.DBus",
		"/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", owner_changed, portal) < 0 ||
	    sd_bus_request_name(portal->bus, BACKEND, 0) < 0)
		goto cleanup;
	result = run(portal) < 0;
cleanup:
	clear_request(&portal->request);
	for (size_t i = 0; i < MAX_SESSIONS; i++)
		clear_session(&portal->sessions[i], true);
	if (portal->bus)
		sd_bus_flush(portal->bus);
	sd_bus_slot_unref(portal->owner_match);
	sd_bus_unref(portal->bus);
	if (portal->loop)
		pw_loop_leave(portal->loop);
	if (loop)
		pw_main_loop_destroy(loop);
	capture_display_close(portal->display);
	if (portal->lock_fd >= 0)
		close(portal->lock_fd);
	clear_directory(portal);
	pw_deinit();
	free(portal);
	return result;
early:
	free(portal);
	return 1;
}
