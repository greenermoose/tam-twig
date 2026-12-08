/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_PORTAL_SOURCES_H
#define TAM_PORTAL_SOURCES_H

#include "capture.h"

#define PORTAL_MONITOR 1U
#define PORTAL_WINDOW 2U
#define PORTAL_MAX_SOURCES 256

struct capture_display;

struct capture_source {
	uint64_t id;
	uint32_t type;
	int32_t x, y, width, height;
	char label[192];
};

struct capture_display *capture_display_open(void);
struct wl_display *capture_display_wayland(struct capture_display *display);
size_t capture_display_sources(struct capture_display *display,
	struct capture_source *sources, size_t limit, uint32_t types);
struct capture_frame *capture_display_start(struct capture_display *display,
	uint64_t id, bool cursor);
void capture_display_close(struct capture_display *display);

#endif
