/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_PORTAL_CAPTURE_H
#define TAM_PORTAL_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-client.h>

struct ext_image_copy_capture_manager_v1;
struct ext_image_capture_source_v1;
struct capture_frame;

enum capture_status {
	CAPTURE_PENDING,
	CAPTURE_READY,
	CAPTURE_FAILED,
};

struct capture_frame *capture_begin(struct wl_shm *shm,
	struct ext_image_copy_capture_manager_v1 *manager,
	struct ext_image_capture_source_v1 *source, bool cursor);
enum capture_status capture_status(const struct capture_frame *capture);
const void *capture_pixels(const struct capture_frame *capture, uint32_t *width,
	uint32_t *height, uint32_t *stride, enum wl_output_transform *transform);
bool capture_next(struct capture_frame *capture);
void capture_end(struct capture_frame *capture);

#endif
