/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "stream.h"

#include <limits.h>
#include <pipewire/pipewire.h>
#include <spa/param/buffers.h>
#include <spa/param/video/format-utils.h>
#include <stdlib.h>
#include <string.h>

struct portal_stream {
	struct pw_stream *stream;
	enum pw_stream_state state;
	uint32_t width, height, stride;
	size_t bytes;
	uint8_t *pixels;
	bool have_frame;
	bool failed;
};

static void stream_state(void *data, enum pw_stream_state previous,
	enum pw_stream_state state, const char *error)
{
	(void)error;
	struct portal_stream *stream = data;
	stream->state = state;
	if (state == PW_STREAM_STATE_ERROR ||
	    (state == PW_STREAM_STATE_UNCONNECTED && previous >= PW_STREAM_STATE_PAUSED))
		stream->failed = true;
	if (state == PW_STREAM_STATE_STREAMING && stream->have_frame &&
	    pw_stream_trigger_process(stream->stream) < 0)
		stream->failed = true;
}

static void stream_format(void *data, uint32_t id, const struct spa_pod *pod)
{
	struct portal_stream *stream = data;
	if (id != SPA_PARAM_Format || !pod)
		return;
	struct spa_video_info_raw format = {0};
	if (spa_format_video_raw_parse(pod, &format) < 0 ||
	    format.format != SPA_VIDEO_FORMAT_BGRx ||
	    format.size.width != stream->width || format.size.height != stream->height) {
		stream->failed = true;
		return;
	}
	uint8_t storage[256];
	struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
	const struct spa_pod *params[] = {
		spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamBuffers,
			SPA_PARAM_Buffers,
			SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(3, 2, 4),
			SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
			SPA_PARAM_BUFFERS_size, SPA_POD_Int((int32_t)stream->bytes),
			SPA_PARAM_BUFFERS_stride, SPA_POD_Int((int32_t)stream->stride),
			SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(
				(1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr))),
	};
	if (pw_stream_update_params(stream->stream, params, 1) < 0)
		stream->failed = true;
}

static void stream_process(void *data)
{
	struct portal_stream *stream = data;
	struct pw_buffer *buffer = pw_stream_dequeue_buffer(stream->stream);
	if (!buffer)
		return;
	if (buffer->buffer->n_datas != 1) {
		stream->failed = true;
		pw_stream_queue_buffer(stream->stream, buffer);
		return;
	}
	struct spa_data *plane = &buffer->buffer->datas[0];
	if (!plane->chunk || !plane->data || plane->maxsize < stream->bytes) {
		stream->failed = true;
		pw_stream_queue_buffer(stream->stream, buffer);
		return;
	}
	plane->chunk->offset = 0;
	plane->chunk->stride = (int32_t)stream->stride;
	plane->chunk->size = 0;
	if (stream->have_frame) {
		memcpy(plane->data, stream->pixels, stream->bytes);
		plane->chunk->size = (uint32_t)stream->bytes;
	}
	if (pw_stream_queue_buffer(stream->stream, buffer) < 0)
		stream->failed = true;
}

static const struct pw_stream_events stream_events = {
	.version = PW_VERSION_STREAM_EVENTS,
	.state_changed = stream_state,
	.param_changed = stream_format,
	.process = stream_process,
};

struct portal_stream *portal_stream_create(struct pw_loop *loop,
	uint32_t width, uint32_t height)
{
	if (!width || !height || width > INT32_MAX / 4 ||
	    height > (256U * 1024U * 1024U) / (width * 4))
		return NULL;
	struct portal_stream *stream = calloc(1, sizeof(*stream));
	if (!stream)
		return NULL;
	stream->width = width;
	stream->height = height;
	stream->stride = width * 4;
	stream->bytes = (size_t)stream->stride * height;
	stream->pixels = malloc(stream->bytes);
	if (!stream->pixels)
		goto fail;
	struct pw_properties *properties = pw_properties_new(
		PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture",
		PW_KEY_MEDIA_ROLE, "Screen", PW_KEY_NODE_NAME, "tamlinux-screen-capture",
		PW_KEY_MEDIA_CLASS, "Video/Source", PW_KEY_NODE_VIRTUAL, "true",
		PW_KEY_NODE_AUTOCONNECT, "false", NULL);
	if (!properties)
		goto fail;
	stream->stream = pw_stream_new_simple(loop, "Tamlinux screen capture",
		properties, &stream_events, stream);
	if (!stream->stream)
		goto fail;
	uint8_t storage[512];
	struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
	struct spa_video_info_raw format = {
		.format = SPA_VIDEO_FORMAT_BGRx,
		.size = SPA_RECTANGLE(width, height),
		.framerate = SPA_FRACTION(0, 1),
		.max_framerate = SPA_FRACTION(30, 1),
	};
	const struct spa_pod *params[] = {
		spa_format_video_raw_build(&builder, SPA_PARAM_EnumFormat, &format),
	};
	if (pw_stream_connect(stream->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
	    PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS, params, 1) < 0)
		goto fail;
	return stream;
fail:
	portal_stream_destroy(stream);
	return NULL;
}

uint32_t portal_stream_node(const struct portal_stream *stream)
{
	return stream->state < PW_STREAM_STATE_PAUSED ? PW_ID_ANY :
		pw_stream_get_node_id(stream->stream);
}

bool portal_stream_failed(const struct portal_stream *stream)
{
	return stream->failed;
}

bool portal_stream_frame(struct portal_stream *stream, const void *pixels,
	uint32_t width, uint32_t height, uint32_t stride)
{
	if (stream->failed || width != stream->width || height != stream->height ||
	    stride < stream->stride)
		return false;
	const uint8_t *rows = pixels;
	for (uint32_t y = 0; y < height; y++)
		memcpy(stream->pixels + (size_t)y * stream->stride, rows + (size_t)y * stride,
			stream->stride);
	stream->have_frame = true;
	return stream->state != PW_STREAM_STATE_STREAMING ||
		pw_stream_trigger_process(stream->stream) >= 0;
}

void portal_stream_destroy(struct portal_stream *stream)
{
	if (!stream)
		return;
	if (stream->stream)
		pw_stream_destroy(stream->stream);
	free(stream->pixels);
	free(stream);
}
