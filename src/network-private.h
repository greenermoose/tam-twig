/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NETWORK_PRIVATE_H
#define NETWORK_PRIVATE_H
#define _GNU_SOURCE
#include "network-widget.h"
#include "dock-util.h"
#include "dock-data.h"
#include <sys/param.h>
#include "network-bus.h"
#include <dbus/dbus.h>

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam.h>
#include <unistd.h>

#define NETWORK_VERSION "0.3.3"
#define STATUS_POLL_MS 8000
#define DETAILS_POLL_MS 1500
#define BAND_POLL_MS 4000
#define PHRASE_MS 2800
#define PING_HISTORY 24
#define PING_AVERAGE 5
#define OUTPUT_LIMIT 65536
#define WIFI_LIST_LIMIT 128
#define QR_CELL 3
#define QR_MAX 128

enum job_kind {
	JOB_NONE = 0,
	JOB_STATUS,
	JOB_DETAILS,
	JOB_BAND,
	JOB_DNS,
	JOB_QR,
	JOB_SPEED
};

struct status_info {
	char kind[16];
	char label[256];
	int strength;
	char frequency[32];
};

struct details_info {
	bool present;
	char iface[64];
	char type[16];
	char ip[64];
	char gateway[64];
	char ssid[256];
	char speed[32];
	char duplex[16];
	double rx_bytes;
	double tx_bytes;
	bool has_rx;
	bool has_router_key;
	bool has_internet_key;
	char router_ping_raw[32];
	char internet_ping_raw[32];
};

struct band_info {
	char band[16];
	char selected[16];
	char available[8][8];
	size_t available_count;
};

struct wifi_net {
	struct dock_wifi_ap ap;
	char ssid[256];
	int strength;
	char security[64];
	bool connected;
	bool known;
};

struct qr_matrix {
	char **rows;
	size_t rows_n;
	size_t cols;
	char meta_iface[64];
	char meta_security[64];
	char meta_ssid[256];
};

struct panel_view {
	atom_widget *root;
	atom_widget *content;
	atom_widget *phrase_label;
	atom_widget *pass_entry;
	atom_widget *ident_entry;
	void (*close_cb)(void);
	int details_timer;
	int band_timer;
	int phrase_timer;
	size_t phrase_index;
	char password_key[256];
	char action_key[256];
	char action_kind[16];
	char failure_key[256];
	char failure_reason[64];
	char pending_band[16];
	char pending_dns[32];
	bool show_qr;
	bool speed_running;
	double speed_down;
	double speed_up;
	bool speed_has_down;
	bool speed_has_up;
};

struct network_state {
	void (*changed_cb)(void);
	bool enabled;
	bool offline;
	char *tooltip;
	char glyph_buf[16];
	struct status_info status;
	struct details_info details;
	struct band_info band;
	char dns_provider[32];
	bool wifi_station;
	bool wifi_enabled;
	bool nm_available;
	bool status_known; /* false until the first answer */
	char route_iface[64];
	char nm_iface[64];
	dock_list *wifi_nets;
	char prev_iface[64];
	double prev_rx;
	double prev_tx;
	int64_t prev_sample_ms;
	double download_rate;
	double upload_rate;
	char ping_iface[64];
	double router_samples[PING_HISTORY];
	double internet_samples[PING_HISTORY];
	size_t router_count;
	size_t internet_count;
	double router_latency;
	double internet_latency;
	int packet_loss;
	bool has_internet_ping;
	bool has_transfer_stats;
	struct panel_view *open_panel;
	tam_exec_proc_t *jobs[JOB_SPEED + 1];
	int status_timer;
	struct qr_matrix qr;
	char *spawn_count_env;
};

extern struct network_state network;

/* network-widget.c */
void network_publish(void);
char **network_closed_env_argv(void);
void network_free_qr(void);
void network_band_done(tam_exec_result_t *res, void *data);
void network_dns_done(tam_exec_result_t *res, void *data);
void network_wifi_action_done(bool success);
void network_qr_done(tam_exec_result_t *res, void *data);
void network_speed_done(tam_exec_result_t *res, void *data);
bool network_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms, const void *input, size_t input_len);

/* network-model.c */
char *network_decode_iw_ssid(const char *raw);
void network_parse_status(const char *raw, struct status_info *out);
int network_wifi_icon_index(int strength);
const char *network_wifi_icon_for(int strength);
const char *network_connection_icon(const char *kind, int signal);
char *network_format_header_speed(const char *mbps);
char *network_band_label(const char *band_id);
char *network_band_section_title(const char *selected, const char *current);
char *network_band_tooltip(const char *band_id);
void network_parse_band_status(const char *raw, struct band_info *out);
void network_parse_details(const char *raw, struct details_info *out);
char *network_format_bytes(double bytes);
char *network_format_rate(double bytes_per_sec);
char *network_format_packet_loss(int percent, bool has_samples);
char *network_format_ping_latency(double ms, bool has_samples);
bool network_requires_credentials(const char *security);
bool network_can_forget_network(const struct wifi_net *net);
int network_cmp_wifi(const void * a, const void * b);
const char *network_wifi_section_title(dock_list *nets, size_t index);
void network_apply_throughput(const struct details_info *sample);
void network_apply_ping(const struct details_info *sample);
char *network_build_tooltip(void);

/* network-panel.c */
bool network_phrase_tick(void *unused);
void network_render_panel(void);

#endif
