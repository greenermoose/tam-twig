/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "stream.h"

#include <pipewire/pipewire.h>
#include <stdio.h>

int main(void)
{
	pw_init(NULL, NULL);
	struct pw_main_loop *main_loop = pw_main_loop_new(NULL);
	if (!main_loop)
		return 1;
	struct pw_loop *loop = pw_main_loop_get_loop(main_loop);
	pw_loop_enter(loop);
	struct portal_stream *stream = portal_stream_create(loop, 64, 64);
	int result = 1;
	if (stream) {
		uint32_t pixels[64 * 64] = {0};
		if (!portal_stream_frame(stream, pixels, 64, 64, 64 * 4))
			goto done;
		for (int attempt = 0; attempt < 100 && !portal_stream_failed(stream); attempt++) {
			if (pw_loop_iterate(loop, 50) < 0)
				break;
			uint32_t node = portal_stream_node(stream);
			if (node != PW_ID_ANY) {
				printf("private PipeWire node: %u\n", node);
				result = 0;
				break;
			}
		}
	}
done:
	portal_stream_destroy(stream);
	pw_loop_leave(loop);
	pw_main_loop_destroy(main_loop);
	pw_deinit();
	return result;
}
