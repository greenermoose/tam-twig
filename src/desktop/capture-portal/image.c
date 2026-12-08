/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "image.h"

#include <png.h>
#include <stdlib.h>
#include <string.h>

struct pixels {
	const uint8_t *bgra;
	uint32_t raw_width, raw_height, stride, width, height;
	enum wl_output_transform transform;
};

static bool get_pixels(struct capture_frame *frame, struct pixels *pixels)
{
	pixels->bgra = capture_pixels(frame, &pixels->raw_width, &pixels->raw_height,
		&pixels->stride, &pixels->transform);
	if (!pixels->bgra || pixels->transform > WL_OUTPUT_TRANSFORM_FLIPPED_270)
		return false;
	bool sideways = pixels->transform & 1;
	pixels->width = sideways ? pixels->raw_height : pixels->raw_width;
	pixels->height = sideways ? pixels->raw_width : pixels->raw_height;
	return true;
}

static const uint8_t *pixel_at(const struct pixels *pixels, uint32_t x, uint32_t y)
{
	uint32_t sx, sy;
	switch (pixels->transform & 3) {
	case WL_OUTPUT_TRANSFORM_90:
		sx = pixels->raw_width - 1 - y;
		sy = x;
		break;
	case WL_OUTPUT_TRANSFORM_180:
		sx = pixels->raw_width - 1 - x;
		sy = pixels->raw_height - 1 - y;
		break;
	case WL_OUTPUT_TRANSFORM_270:
		sx = y;
		sy = pixels->raw_height - 1 - x;
		break;
	default:
		sx = x;
		sy = y;
		break;
	}
	if (pixels->transform & WL_OUTPUT_TRANSFORM_FLIPPED)
		sx = pixels->raw_width - 1 - sx;
	return pixels->bgra + (size_t)sy * pixels->stride + (size_t)sx * 4;
}

const void *upright_pixels(struct capture_frame *frame, uint8_t **allocation,
	uint32_t *width, uint32_t *height, uint32_t *stride)
{
	struct pixels pixels;
	*allocation = NULL;
	if (!get_pixels(frame, &pixels))
		return NULL;
	*width = pixels.width;
	*height = pixels.height;
	*stride = pixels.width * 4;
	if (pixels.transform == WL_OUTPUT_TRANSFORM_NORMAL)
		return pixels.bgra;
	*allocation = malloc((size_t)*stride * *height);
	if (!*allocation)
		return NULL;
	for (uint32_t y = 0; y < *height; y++)
		for (uint32_t x = 0; x < *width; x++)
			memcpy(*allocation + (size_t)y * *stride + (size_t)x * 4,
				pixel_at(&pixels, x, y), 4);
	return *allocation;
}

static const uint8_t *logical_pixel(const struct pixels *pixels,
	const struct capture_source *source, int64_t x, int64_t y)
{
	x -= source->x;
	y -= source->y;
	if (x < 0 || y < 0 || x >= source->width || y >= source->height)
		return NULL;
	return pixel_at(pixels, (uint32_t)(x * pixels->width / source->width),
		(uint32_t)(y * pixels->height / source->height));
}

bool sample_color(const struct portal_image *image, int32_t x, int32_t y,
	double color[3])
{
	struct pixels pixels;
	if (!get_pixels(image->frame, &pixels))
		return false;
	const uint8_t *rgb = logical_pixel(&pixels, &image->source, x, y);
	if (!rgb)
		return false;
	color[0] = rgb[2] / 255.0;
	color[1] = rgb[1] / 255.0;
	color[2] = rgb[0] / 255.0;
	return true;
}

bool write_screenshot(FILE *file, const struct portal_image *images,
	size_t count, int32_t x, int32_t y, uint32_t width, uint32_t height)
{
	if (!width || !height || width > 16384 || height > 16384 ||
	    (uint64_t)width * height > 64U * 1024U * 1024U)
		return false;
	uint8_t *bgr = calloc((size_t)width * height, 3);
	if (!bgr)
		return false;
	for (size_t i = 0; i < count; i++) {
		struct pixels pixels;
		if (!get_pixels(images[i].frame, &pixels)) {
			free(bgr);
			return false;
		}
		const struct capture_source *source = &images[i].source;
		int64_t left = source->x > x ? source->x : x;
		int64_t top = source->y > y ? source->y : y;
		int64_t right = (int64_t)source->x + source->width;
		int64_t bottom = (int64_t)source->y + source->height;
		if (right > (int64_t)x + width)
			right = (int64_t)x + width;
		if (bottom > (int64_t)y + height)
			bottom = (int64_t)y + height;
		for (int64_t row = top; row < bottom; row++)
			for (int64_t col = left; col < right; col++)
				memcpy(bgr + ((size_t)(row - y) * width + (size_t)(col - x)) * 3,
					logical_pixel(&pixels, source, col, row), 3);
	}
	png_image result = {.version = PNG_IMAGE_VERSION, .width = width,
		.height = height, .format = PNG_FORMAT_BGR};
	bool ok = png_image_write_to_stdio(&result, file, 0, bgr, 0, NULL);
	png_image_free(&result);
	free(bgr);
	return ok;
}
