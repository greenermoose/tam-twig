/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sources.h"
#include "ext-image-capture-source-v1-client.h"
#include "ext-image-copy-capture-v1-client.h"
#include "ext-foreign-toplevel-list-v1-client.h"
#include "xdg-output-unstable-v1-client.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct source {
	struct capture_source info;
	uint32_t name;
	struct wl_output *output;
	struct zxdg_output_v1 *logical_output;
	struct ext_foreign_toplevel_handle_v1 *window;
};

struct capture_display {
	struct wl_display *wayland;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct ext_image_copy_capture_manager_v1 *copy;
	struct ext_output_image_capture_source_manager_v1 *outputs;
	struct ext_foreign_toplevel_image_capture_source_manager_v1 *windows;
	struct ext_foreign_toplevel_list_v1 *toplevels;
	struct zxdg_output_manager_v1 *logical_outputs;
	struct source items[PORTAL_MAX_SOURCES];
	uint64_t next_id;
};

static struct source *reserve(struct capture_display *display, uint32_t type)
{
	for (size_t i = 0; i < PORTAL_MAX_SOURCES; ++i) {
		struct source *item = &display->items[i];
		if (item->info.id)
			continue;
		item->info.id = ++display->next_id;
		item->info.type = type;
		return item;
	}
	return NULL;
}

static void release(struct source *source)
{
	if (source->logical_output)
		zxdg_output_v1_destroy(source->logical_output);
	if (source->output)
		wl_output_destroy(source->output);
	if (source->window)
		ext_foreign_toplevel_handle_v1_destroy(source->window);
	memset(source, 0, sizeof(*source));
}

static void output_pos(void *data, struct zxdg_output_v1 *output, int32_t x, int32_t y)
{
	(void)output;
	struct source *source = data;
	source->info.x = x;
	source->info.y = y;
}

static void output_size(void *data, struct zxdg_output_v1 *output, int32_t width, int32_t height)
{
	(void)output;
	struct source *source = data;
	source->info.width = width;
	source->info.height = height;
}

static void output_name(void *data, struct zxdg_output_v1 *output, const char *name)
{
	(void)output;
	struct source *source = data;
	if (!source->info.label[0])
		snprintf(source->info.label, sizeof(source->info.label), "Monitor · %.150s", name);
}

static void output_description(void *data, struct zxdg_output_v1 *output, const char *description)
{
	(void)output;
	struct source *source = data;
	snprintf(source->info.label, sizeof(source->info.label), "Monitor · %.150s", description);
}

static void output_done(void *data, struct zxdg_output_v1 *output)
{
	(void)data; (void)output;
}

static const struct zxdg_output_v1_listener output_events = {
	.logical_position = output_pos, .logical_size = output_size, .done = output_done,
	.name = output_name, .description = output_description,
};

static void attach_logical_output(struct capture_display *display, struct source *item)
{
	if (!display->logical_outputs || !item->output || item->logical_output)
		return;
	item->logical_output = zxdg_output_manager_v1_get_xdg_output(display->logical_outputs,
		item->output);
	if (item->logical_output)
		zxdg_output_v1_add_listener(item->logical_output, &output_events, item);
}

static void window_closed(void *data, struct ext_foreign_toplevel_handle_v1 *window)
{
	(void)window;
	release(data);
}

static void window_done(void *data, struct ext_foreign_toplevel_handle_v1 *window)
{
	(void)data; (void)window;
}

static void window_title(void *data, struct ext_foreign_toplevel_handle_v1 *window,
	const char *title)
{
	(void)window;
	struct source *source = data;
	snprintf(source->info.label, sizeof(source->info.label), "Window · %.150s", title);
}

static void window_metadata(void *data, struct ext_foreign_toplevel_handle_v1 *window,
	const char *value)
{
	(void)data; (void)window; (void)value;
}

static const struct ext_foreign_toplevel_handle_v1_listener window_events = {
	.closed = window_closed, .done = window_done, .title = window_title,
	.app_id = window_metadata, .identifier = window_metadata,
};

static void window_added(void *data, struct ext_foreign_toplevel_list_v1 *list,
	struct ext_foreign_toplevel_handle_v1 *window)
{
	(void)list;
	struct source *source = reserve(data, PORTAL_WINDOW);
	if (!source) {
		ext_foreign_toplevel_handle_v1_destroy(window);
		return;
	}
	source->window = window;
	snprintf(source->info.label, sizeof(source->info.label), "Window %llu",
		(unsigned long long)source->info.id);
	ext_foreign_toplevel_handle_v1_add_listener(window, &window_events, source);
}

static void list_finished(void *data, struct ext_foreign_toplevel_list_v1 *list)
{
	struct capture_display *display = data;
	ext_foreign_toplevel_list_v1_destroy(list);
	display->toplevels = NULL;
}

static const struct ext_foreign_toplevel_list_v1_listener list_events = {
	.toplevel = window_added, .finished = list_finished,
};

static void global_added(void *data, struct wl_registry *registry, uint32_t name,
	const char *interface, uint32_t version)
{
	struct capture_display *display = data;
	if (!strcmp(interface, wl_shm_interface.name)) {
		display->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	} else if (!strcmp(interface, ext_image_copy_capture_manager_v1_interface.name)) {
		display->copy = wl_registry_bind(registry, name,
			&ext_image_copy_capture_manager_v1_interface, 1);
	} else if (!strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name)) {
		display->outputs = wl_registry_bind(registry, name,
			&ext_output_image_capture_source_manager_v1_interface, 1);
	} else if (!strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name)) {
		display->windows = wl_registry_bind(registry, name,
			&ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
	} else if (!strcmp(interface, ext_foreign_toplevel_list_v1_interface.name)) {
		display->toplevels = wl_registry_bind(registry, name,
			&ext_foreign_toplevel_list_v1_interface, 1);
		if (display->toplevels)
			ext_foreign_toplevel_list_v1_add_listener(display->toplevels, &list_events, display);
	} else if (!strcmp(interface, zxdg_output_manager_v1_interface.name)) {
		display->logical_outputs = wl_registry_bind(registry, name,
			&zxdg_output_manager_v1_interface, version < 2 ? version : 2);
		for (size_t i = 0; i < PORTAL_MAX_SOURCES; ++i)
			attach_logical_output(display, &display->items[i]);
	} else if (!strcmp(interface, wl_output_interface.name)) {
		struct source *source = reserve(display, PORTAL_MONITOR);
		if (source) {
			source->name = name;
			source->output = wl_registry_bind(registry, name, &wl_output_interface, 1);
			attach_logical_output(display, source);
		}
	}
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name)
{
	(void)registry;
	struct capture_display *display = data;
	for (size_t i = 0; i < PORTAL_MAX_SOURCES; i++)
		if (display->items[i].output && display->items[i].name == name) {
			release(&display->items[i]);
			break;
		}
}

static const struct wl_registry_listener globals = {
	.global = global_added, .global_remove = global_removed,
};

struct capture_display *capture_display_open(void)
{
	if (!getenv("WAYLAND_SOCKET"))
		return NULL;
	struct capture_display *display = calloc(1, sizeof(*display));
	if (!display)
		return NULL;
	display->wayland = wl_display_connect(NULL);
	if (!display->wayland)
		goto fail;
	display->registry = wl_display_get_registry(display->wayland);
	if (!display->registry)
		goto fail;
	wl_registry_add_listener(display->registry, &globals, display);
	if (wl_display_roundtrip(display->wayland) < 0 ||
	    !display->shm || !display->copy || !display->outputs || !display->logical_outputs ||
	    wl_display_roundtrip(display->wayland) < 0)
		goto fail;
	return display;
fail:
	capture_display_close(display);
	return NULL;
}

struct wl_display *capture_display_wayland(struct capture_display *display)
{
	return display->wayland;
}

size_t capture_display_sources(struct capture_display *display,
	struct capture_source *sources, size_t limit, uint32_t types)
{
	size_t count = 0;
	for (size_t i = 0; i < PORTAL_MAX_SOURCES && count < limit; ++i) {
		struct source *item = &display->items[i];
		if (!(item->info.type & types))
			continue;
		if (item->output && item->info.width > 0 && item->info.height > 0)
			sources[count++] = item->info;
		if (item->window && display->windows)
			sources[count++] = item->info;
	}
	return count;
}

struct capture_frame *capture_display_start(struct capture_display *display, uint64_t id,
	bool cursor)
{
	for (size_t i = 0; i < PORTAL_MAX_SOURCES; ++i) {
		struct source *item = &display->items[i];
		if (item->info.id != id || !id)
			continue;
		struct ext_image_capture_source_v1 *source = NULL;
		if (item->output)
			source = ext_output_image_capture_source_manager_v1_create_source(
				display->outputs, item->output);
		if (item->window && display->windows)
			source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
				display->windows, item->window);
		if (!source)
			return NULL;
		struct capture_frame *frame = capture_begin(display->shm, display->copy, source, cursor);
		ext_image_capture_source_v1_destroy(source);
		return frame;
	}
	return NULL;
}

void capture_display_close(struct capture_display *display)
{
	if (!display)
		return;
	if (display->wayland)
		wl_display_disconnect(display->wayland);
	free(display);
}
