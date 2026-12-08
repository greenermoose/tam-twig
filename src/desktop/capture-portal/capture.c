/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "capture.h"
#include "ext-image-copy-capture-v1-client.h"

#include <limits.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define MAX_FRAME_BYTES (256U * 1024U * 1024U)

struct capture_frame {
	struct wl_shm *shm;
	struct ext_image_copy_capture_session_v1 *session;
	struct ext_image_copy_capture_frame_v1 *frame;
	struct wl_buffer *buffer;
	void *data;
	size_t bytes;
	uint32_t width, height, stride;
	uint32_t next_width, next_height, next_format;
	bool have_format, constraints_ready, reconfigure, stopped;
	enum capture_status status;
	enum wl_output_transform transform;
};

static void clear_buffer(struct capture_frame *capture)
{
	if (capture->buffer)
		wl_buffer_destroy(capture->buffer);
	if (capture->data)
		munmap(capture->data, capture->bytes);
	capture->buffer = NULL;
	capture->data = NULL;
}

static bool make_buffer(struct capture_frame *capture)
{
	uint32_t width = capture->next_width, height = capture->next_height;
	if (!capture->have_format || !width || !height || width > INT_MAX / 4 ||
	    height > MAX_FRAME_BYTES / (width * 4))
		return false;
	size_t bytes = (size_t)width * 4 * height;
	int fd = memfd_create("tamlinux-portal-capture", MFD_CLOEXEC);
	if (fd < 0)
		return false;
	void *data = MAP_FAILED;
	struct wl_shm_pool *pool = NULL;
	if (ftruncate(fd, (off_t)bytes) == 0) {
		data = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (data != MAP_FAILED)
			pool = wl_shm_create_pool(capture->shm, fd, (int32_t)bytes);
	}
	close(fd);
	if (!pool) {
		if (data != MAP_FAILED)
			munmap(data, bytes);
		return false;
	}
	struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, (int32_t)width,
		(int32_t)height, (int32_t)(width * 4), capture->next_format);
	wl_shm_pool_destroy(pool);
	if (!buffer) {
		munmap(data, bytes);
		return false;
	}
	clear_buffer(capture);
	capture->buffer = buffer;
	capture->data = data;
	capture->bytes = bytes;
	capture->width = width;
	capture->height = height;
	capture->stride = width * 4;
	return true;
}

static void transform(void *data, struct ext_image_copy_capture_frame_v1 *frame,
	uint32_t value)
{
	(void)frame;
	((struct capture_frame *)data)->transform = value;
}

static void damage(void *data, struct ext_image_copy_capture_frame_v1 *frame,
	int32_t x, int32_t y, int32_t width, int32_t height)
{
	(void)data; (void)frame; (void)x; (void)y; (void)width; (void)height;
}

static void presentation(void *data, struct ext_image_copy_capture_frame_v1 *frame,
	uint32_t high, uint32_t low, uint32_t nanoseconds)
{
	(void)data; (void)frame; (void)high; (void)low; (void)nanoseconds;
}

static void finish_frame(struct capture_frame *capture, enum capture_status status)
{
	ext_image_copy_capture_frame_v1_destroy(capture->frame);
	capture->frame = NULL;
	capture->status = status;
}

static void ready(void *data, struct ext_image_copy_capture_frame_v1 *frame)
{
	(void)frame;
	finish_frame(data, CAPTURE_READY);
}

static void failed(void *data, struct ext_image_copy_capture_frame_v1 *frame,
	uint32_t reason)
{
	(void)frame;
	struct capture_frame *capture = data;
	finish_frame(capture, CAPTURE_FAILED);
	if (reason == EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS &&
	    capture->constraints_ready && capture->reconfigure)
		capture_next(capture);
}

static const struct ext_image_copy_capture_frame_v1_listener frame_listener = {
	.transform = transform, .damage = damage, .presentation_time = presentation,
	.ready = ready, .failed = failed,
};

bool capture_next(struct capture_frame *capture)
{
	if (capture->stopped || capture->frame || !capture->constraints_ready)
		return false;
	if ((!capture->buffer || capture->reconfigure) && !make_buffer(capture)) {
		capture->status = CAPTURE_FAILED;
		return false;
	}
	capture->reconfigure = false;
	capture->frame = ext_image_copy_capture_session_v1_create_frame(capture->session);
	if (!capture->frame) {
		capture->status = CAPTURE_FAILED;
		return false;
	}
	ext_image_copy_capture_frame_v1_add_listener(capture->frame, &frame_listener, capture);
	ext_image_copy_capture_frame_v1_attach_buffer(capture->frame, capture->buffer);
	ext_image_copy_capture_frame_v1_damage_buffer(capture->frame, 0, 0,
		(int32_t)capture->width, (int32_t)capture->height);
	ext_image_copy_capture_frame_v1_capture(capture->frame);
	capture->status = CAPTURE_PENDING;
	return true;
}

static void begin_constraints(struct capture_frame *capture)
{
	if (capture->constraints_ready) {
		capture->have_format = false;
		capture->next_width = capture->next_height = 0;
		capture->constraints_ready = false;
	}
}

static void buffer_size(void *data, struct ext_image_copy_capture_session_v1 *session,
	uint32_t width, uint32_t height)
{
	(void)session;
	struct capture_frame *capture = data;
	begin_constraints(capture);
	capture->next_width = width;
	capture->next_height = height;
}

static void shm_format(void *data, struct ext_image_copy_capture_session_v1 *session,
	uint32_t format)
{
	(void)session;
	struct capture_frame *capture = data;
	begin_constraints(capture);
	if (format == WL_SHM_FORMAT_XRGB8888 || format == WL_SHM_FORMAT_ARGB8888) {
		if (!capture->have_format || format == WL_SHM_FORMAT_XRGB8888)
			capture->next_format = format;
		capture->have_format = true;
	}
}

static void dmabuf_device(void *data, struct ext_image_copy_capture_session_v1 *session,
	struct wl_array *device)
{
	(void)session; (void)device;
	begin_constraints(data);
}

static void dmabuf_format(void *data, struct ext_image_copy_capture_session_v1 *session,
	uint32_t format, struct wl_array *modifiers)
{
	(void)session; (void)format; (void)modifiers;
	begin_constraints(data);
}

static void constraints_done(void *data, struct ext_image_copy_capture_session_v1 *session)
{
	(void)session;
	struct capture_frame *capture = data;
	capture->constraints_ready = true;
	capture->reconfigure = true;
	if (!capture->frame && capture->status != CAPTURE_READY)
		capture_next(capture);
}

static void stopped(void *data, struct ext_image_copy_capture_session_v1 *session)
{
	(void)session;
	struct capture_frame *capture = data;
	capture->stopped = true;
	capture->status = CAPTURE_FAILED;
}

static const struct ext_image_copy_capture_session_v1_listener session_listener = {
	.buffer_size = buffer_size, .shm_format = shm_format,
	.dmabuf_device = dmabuf_device, .dmabuf_format = dmabuf_format,
	.done = constraints_done, .stopped = stopped,
};

struct capture_frame *capture_begin(struct wl_shm *shm,
	struct ext_image_copy_capture_manager_v1 *manager,
	struct ext_image_capture_source_v1 *source, bool cursor)
{
	struct capture_frame *capture = calloc(1, sizeof(*capture));
	if (!capture)
		return NULL;
	capture->shm = shm;
	uint32_t options = cursor ? EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS : 0;
	capture->session = ext_image_copy_capture_manager_v1_create_session(manager, source, options);
	if (!capture->session) {
		free(capture);
		return NULL;
	}
	ext_image_copy_capture_session_v1_add_listener(capture->session, &session_listener, capture);
	return capture;
}

enum capture_status capture_status(const struct capture_frame *capture)
{
	return capture->status;
}

const void *capture_pixels(const struct capture_frame *capture, uint32_t *width,
	uint32_t *height, uint32_t *stride, enum wl_output_transform *transform)
{
	if (capture->status != CAPTURE_READY)
		return NULL;
	*width = capture->width;
	*height = capture->height;
	*stride = capture->stride;
	*transform = capture->transform;
	return capture->data;
}

void capture_end(struct capture_frame *capture)
{
	if (!capture)
		return;
	if (capture->frame)
		ext_image_copy_capture_frame_v1_destroy(capture->frame);
	ext_image_copy_capture_session_v1_destroy(capture->session);
	clear_buffer(capture);
	free(capture);
}
