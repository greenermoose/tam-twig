/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_PORTAL_STREAM_H
#define TAM_PORTAL_STREAM_H

#include <stdbool.h>
#include <stdint.h>

struct pw_loop;
struct portal_stream;

struct portal_stream *portal_stream_create(struct pw_loop *loop,
	uint32_t width, uint32_t height);
uint32_t portal_stream_node(const struct portal_stream *stream);
bool portal_stream_failed(const struct portal_stream *stream);
bool portal_stream_frame(struct portal_stream *stream, const void *pixels,
	uint32_t width, uint32_t height, uint32_t stride);
void portal_stream_destroy(struct portal_stream *stream);

#endif
