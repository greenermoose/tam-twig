/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One authorized capture connection. The selection uses logical coordinates. */
#include "image.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	int x, y, w, h, n = 0;
	if (argc != 4 || strcmp(argv[1], "-g") ||
	    sscanf(argv[2], "%9d,%9d %6dx%6d%n", &x, &y, &w, &h, &n) != 4 ||
	    argv[2][n] || w <= 0 || h <= 0 || w > 16384 || h > 16384)
		return 2;
	alarm(4);
	struct capture_display *display = capture_display_open();
	if (!display)
		return 1;
	struct capture_source outputs[17];
	struct portal_image images[16];
	size_t count = capture_display_sources(display, outputs, 17, PORTAL_MONITOR);
	size_t used = 0;
	bool ok = false;
	if (count > 16)
		goto done;
	for (size_t i = 0; i < count; i++) {
		struct capture_source s = outputs[i];
		if (s.x >= x + w || s.y >= y + h || (int64_t)s.x + s.width <= x ||
		    (int64_t)s.y + s.height <= y)
			continue;
		struct capture_frame *frame = capture_display_start(display, s.id, false);
		if (!frame)
			goto done;
		images[used++] = (struct portal_image){frame, s};
	}
	if (!used)
		goto done;
	for (size_t i = 0; i < used; i++) {
		while (capture_status(images[i].frame) == CAPTURE_PENDING)
			if (wl_display_dispatch(capture_display_wayland(display)) < 0)
				goto done;
		if (capture_status(images[i].frame) != CAPTURE_READY)
			goto done;
	}
	FILE *file = fopen(argv[3], "wbx");
	if (file) {
		ok = write_screenshot(file, images, used, x, y, w, h);
		if (fclose(file) != 0)
			ok = false;
		if (!ok)
			unlink(argv[3]);
	}
done:
	for (size_t i = 0; i < used; i++)
		capture_end(images[i].frame);
	capture_display_close(display);
	return ok ? 0 : 1;
}
