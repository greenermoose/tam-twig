/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_PORTAL_IMAGE_H
#define TAM_PORTAL_IMAGE_H

#include "sources.h"
#include <stdio.h>

struct portal_image {
	struct capture_frame *frame;
	struct capture_source source;
};

bool write_screenshot(FILE *file, const struct portal_image *images,
	size_t count, int32_t x, int32_t y, uint32_t width, uint32_t height);
bool sample_color(const struct portal_image *image, int32_t x, int32_t y,
	double color[3]);
const void *upright_pixels(struct capture_frame *frame, uint8_t **allocation,
	uint32_t *width, uint32_t *height, uint32_t *stride);

#endif
