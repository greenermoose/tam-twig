/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BLUETOOTH_PRIVATE_H
#define BLUETOOTH_PRIVATE_H
#define _GNU_SOURCE
#include "bluetooth-widget.h"
#include "dock-util.h"
#include "dock-data.h"
#include <sys/param.h>
#include "dock-bus.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam.h>

#define BLUETOOTH_VERSION "0.3.4"
#define STATUS_POLL_MS 4000
#define PANEL_POLL_MS 1500
#define DISCOVERY_RETRY_MS 1000
#define PHRASE_MS 2800
#define PENDING_TIMEOUT_MS 20000
#define AUDIO_RETRY_MS 500
#define AUDIO_RETRY_MAX 8
#define OUTPUT_LIMIT 65536
#define DEVICE_LIMIT 128

enum job_kind {
	JOB_NONE = 0,
	JOB_ACTION,
	JOB_AUDIO,
	JOB_LAST = JOB_AUDIO
};

struct bt_device {
	char address[32];
	char path[256];
	char name[256];
	bool connected;
	bool paired;
	bool trusted;
	bool battery_available;
	int battery_percent;
	char pending[16]; /* connecting|disconnecting|forgetting */
};

struct panel_view {
	atom_widget *root;
	atom_widget *content;
	atom_widget *phrase_label;
	void (*close_cb)(void);
	int poll_timer;
	int phrase_timer;
	int discovery_timer;
	int pending_timer;
	int audio_timer;
	size_t phrase_index;
	bool owes_discovery_stop;
	char audio_address[32];
	char audio_name[256];
	int audio_attempts;
};

#define BLUEZ_ADAPTER "org.bluez.Adapter1"
#define BLUEZ_DEVICE "org.bluez.Device1"
#define BLUEZ_BATTERY "org.bluez.Battery1"
#define OBJECT_MANAGER "org.freedesktop.DBus.ObjectManager"

struct bluetooth_state {
	void (*changed_cb)(void);
	bool enabled;
	bool offline;
	bool adapter_present;
	bool powered;
	bool discovering;
	char adapter_address[32];
	char *tooltip;
	char glyph_buf[16];
	dock_list *devices;
	struct panel_view *open_panel;
	tam_exec_proc_t *jobs[JOB_LAST + 1];
	int status_timer;
	char *spawn_count_env;
	struct dock_bus bluez;
	char *bluez_owner;
	char adapter_path[256];
	bool pairable, snapshot_dirty;
	tam_dbus_id_t snapshot, changes, objects, device_call, scan_call;
	char target_path[256], target_address[32], scan_adapter[256];
	bool scan_wanted, scan_started, changed_pairable;
};

extern struct bluetooth_state bluetooth;

/* bluetooth-widget.c */
bool bluetooth_is_uuid_like(const char *value);
bool bluetooth_is_address_like(const char *value);
bool bluetooth_valid_address(const char *value);
bool bluetooth_has_human_name(const char *name);
const char *bluetooth_device_label(const struct bt_device *dev);
const char *bluetooth_icon(bool present, bool on, bool has_connected);
const char *bluetooth_hero_status_text(bool present, bool on, size_t phrase_index);
const char *bluetooth_section_for_device(const struct bt_device *dev);
const char *bluetooth_scroll_section_title(const char *section, bool first_of_section);
bool bluetooth_forget_available(const char *section);
char *bluetooth_device_status_text(const struct bt_device *dev, const char *section);
bool bluetooth_address_in_text(const char *haystack, const char *address);
void bluetooth_free_device(void * p);
struct bt_device *bluetooth_find_device(const char *address);
size_t bluetooth_connected_count(void);
void bluetooth_sync_pending(void);
void bluetooth_set_pending(const char *address, const char *action);
void bluetooth_publish(void);
char **bluetooth_closed_env_argv(void);
void bluetooth_clear_job(enum job_kind kind);
bool bluetooth_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms);
bool bluetooth_load_fixture(void);
void bluetooth_poll_status(void);
void bluetooth_on_bluez_owner(const char *owner, void *data);
void bluetooth_action_done(tam_exec_result_t *res, void *data);
void bluetooth_start_discovery(void);
void bluetooth_stop_discovery(void);
void bluetooth_stop_bluez(void);
bool bluetooth_status_tick(void *unused);
bool bluetooth_panel_tick(void *unused);
bool bluetooth_discovery_tick(void *unused);
bool bluetooth_phrase_tick(void *unused);
bool bluetooth_pending_tick(void *unused);
void bluetooth_schedule_audio_switch(const struct bt_device *dev);

/* bluetooth-panel.c */
void bluetooth_render_panel(void);

#endif
