/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sources.h"
#include "ext-image-capture-source-v1-client.h"
#include "ext-image-copy-capture-v1-client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct globals {
	struct wl_shm *shm;
	struct wl_output *output;
	struct ext_image_copy_capture_manager_v1 *manager;
	struct ext_output_image_capture_source_manager_v1 *sources;
};

static void global_added(void *data, struct wl_registry *registry, uint32_t name,
	const char *interface, uint32_t version)
{
	(void)version;
	struct globals *globals = data;
	if (!strcmp(interface, wl_shm_interface.name))
		globals->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	if (!globals->output && !strcmp(interface, wl_output_interface.name))
		globals->output = wl_registry_bind(registry, name, &wl_output_interface, 1);
	if (!strcmp(interface, ext_image_copy_capture_manager_v1_interface.name))
		globals->manager = wl_registry_bind(registry, name,
			&ext_image_copy_capture_manager_v1_interface, 1);
	if (!strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name))
		globals->sources = wl_registry_bind(registry, name,
			&ext_output_image_capture_source_manager_v1_interface, 1);
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name)
{
	(void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener listener = {
	.global = global_added, .global_remove = global_removed,
};

static int check_authorized(void)
{
	struct capture_display *display = capture_display_open();
	if (!display)
		return 1;
	struct capture_source source;
	struct capture_frame *capture = NULL;
	if (capture_display_sources(display, &source, 1, PORTAL_MONITOR) == 1)
		capture = capture_display_start(display, source.id, false);
	int result = 1;
	if (capture) {
		struct wl_display *wayland = capture_display_wayland(display);
		while (capture_status(capture) == CAPTURE_PENDING && wl_display_dispatch(wayland) >= 0)
			;
		uint32_t width, height, stride;
		enum wl_output_transform transform;
		if (capture_pixels(capture, &width, &height, &stride, &transform) &&
		    width > 0 && height > 0 && stride == width * 4) {
			printf("authorized frame: %ux%u stride %u transform %u\n", width, height,
				stride, (unsigned)transform);
			result = 0;
		}
		capture_end(capture);
	}
	capture_display_close(display);
	return result;
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--authorized"))
		return check_authorized();
	if (argc != 1 || getenv("WAYLAND_SOCKET"))
		return 1;
	struct wl_display *display = wl_display_connect(NULL);
	if (!display)
		return 1;
	struct globals globals = {0};
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &listener, &globals);
	int result = wl_display_roundtrip(display) < 0 || !globals.output ||
		globals.manager || globals.sources;
	wl_display_disconnect(display);
	return result;
}
