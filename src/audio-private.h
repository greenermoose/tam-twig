/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef AUDIO_PRIVATE_H
#define AUDIO_PRIVATE_H
#define _GNU_SOURCE
#include "audio-widget.h"
#include "dock-util.h"
#include <glib.h>

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam.h>

#define AUDIO_VERSION "0.3.5"
#define STATUS_POLL_MS 4000
#define PANEL_POLL_MS 1500
#define VOLSINK_POLL_MS 15000
#define AVAIL_POLL_MS 5000
#define OUTPUT_LIMIT 1048576
#define DEVICE_LIMIT 128

enum job_kind {
	JOB_NONE = 0,
	JOB_STATUS,
	JOB_VOLSINK,
	JOB_AVAIL,
	JOB_ACTION,
	JOB_LAST = JOB_ACTION
};

enum vol_side {
	VOL_OUTPUT = 1,
	VOL_INPUT = 2
};

struct audio_device {
	uint32_t index;
	char name[256];
	char description[256];
	char nick[256];
	char icon[128];
	char product[128];
	double volume;
	bool muted;
};

struct panel_view {
	atom_widget *root;
	atom_widget *content;
	void (*close_cb)(void);
	int poll_timer;
	int avail_timer;
};

struct audio_state {
	void (*changed_cb)(void);
	bool enabled;
	bool offline;
	char *tooltip;
	char glyph_buf[16];
	char default_sink[256];
	char default_source[256];
	char volume_sink_name[256];
	GPtrArray *sinks;
	GPtrArray *sources;
	GHashTable *sink_available; /* name -> gboolean present; missing means available */
	struct panel_view *open_panel;
	tam_exec_proc_t *jobs[JOB_LAST + 1];
	int status_timer;
	int volsink_timer;
	char *spawn_count_env;
	int vol_bar_width[3];
};

extern struct audio_state audio;

/* audio-widget.c */
double audio_clamp01(double v);
const char *audio_output_volume_name(double volume, bool muted);
void audio_parse_sink_availability(const char *raw, GHashTable *out);
char *audio_friendly_device_label(const char *text);
char *audio_node_label(const struct audio_device *dev);
bool audio_is_headphones(const struct audio_device *dev);
const char *audio_sink_glyph(const struct audio_device *dev);
const char *audio_source_glyph(const struct audio_device *dev);
const char *audio_output_icon(const struct audio_device *sink, double volume, bool muted);
bool audio_is_monitor_source(const char *name);
bool audio_sink_is_available(const char *name);
void audio_free_device(gpointer p);
struct audio_device *audio_find_by_name(GPtrArray *list, const char *name);
struct audio_device *audio_volume_sink(void);
struct audio_device *audio_default_source_dev(void);
void audio_publish(void);
char **audio_closed_env_argv(void);
void audio_clear_job(enum job_kind kind);
bool audio_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms);
void audio_start_detached(const char *const argv[]);
void audio_parse_status_payload(const char *raw);
bool audio_load_fixture(void);
void audio_poll_status(void);
void audio_poll_volsink(void);
void audio_poll_availability(void);
void audio_action_done(tam_exec_result_t *res, void *data);
bool audio_status_tick(void *unused);
bool audio_volsink_tick(void *unused);
bool audio_panel_tick(void *unused);
bool audio_avail_tick(void *unused);

/* audio-panel.c */
void audio_set_device_volume(struct audio_device *dev, double volume, bool is_source);
void audio_render_panel(void);

#endif
