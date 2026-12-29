/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "network-private.h"

struct network_state network = {
	.router_latency = -1,
	.internet_latency = -1,
};

void network_publish(void)
{
	dock_copy(network.glyph_buf, network_connection_icon(network.status.kind, network.status.strength), sizeof(network.glyph_buf));
	free(network.tooltip);
	network.tooltip = network_build_tooltip();
	if (network.changed_cb)
		network.changed_cb();
}

/* ---------- closed-env spawn ---------- */

char **network_closed_env_argv(void)
{
	static const char *const keys[] = {
		"HOME", "LC_ALL", "LANG", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
		"XDG_STATE_HOME", "XDG_CACHE_HOME", "DBUS_SYSTEM_BUS_ADDRESS", NULL
	};
	return dock_closed_env(keys);
}

static void bump_spawn(void)
{
	if (!network.spawn_count_env)
		return;
	const char *cur = getenv(network.spawn_count_env);
	int n = cur ? atoi(cur) : 0;
	DOCK_OWNED(char) *next = dock_format("%d", n + 1);
	setenv(network.spawn_count_env, next, true);
}

static void clear_job(enum job_kind kind)
{
	DOCK_CLEAR(&network.jobs[kind], tam_exec_finish);
}

static void free_wifi_net(void * p)
{
	free(p);
}

static void clear_wifi(void)
{
	if (network.wifi_nets)
		dock_list_trim(network.wifi_nets, 0);
}

void network_free_qr(void)
{
	if (network.qr.rows) {
		for (size_t i = 0; i < network.qr.rows_n; i++)
			free(network.qr.rows[i]);
		free(network.qr.rows);
	}
	memset(&network.qr, 0, sizeof(network.qr));
}

/* ---------- offline fixture ---------- */

static bool load_fixture(void)
{
	const char *path = getenv("TAMLINUX_NETWORK_FIXTURE");
	if (!path || !*path)
		return false;
	tam_jtree *doc = tam_jtree_read_file(path, OUTPUT_LIMIT, TAM_JTREE_OBJECT, NULL);
	if (!doc)
		return false;
	memset(&network.status, 0, sizeof(network.status));
	memset(&network.details, 0, sizeof(network.details));
	memset(&network.band, 0, sizeof(network.band));
	dock_copy(network.status.kind, tam_jtree_str(doc, "kind", "disconnected"), sizeof(network.status.kind));
	network.status_known = true;
	dock_copy(network.status.label, tam_jtree_str(doc, "label", ""), sizeof(network.status.label));
	network.status.strength = (int)tam_jtree_num(doc, "signal", -1);
	dock_copy(network.status.frequency, tam_jtree_str(doc, "frequency", ""), sizeof(network.status.frequency));
	const char *iface = tam_jtree_str(doc, "iface", "");
	if (*iface) {
		network.details.present = true;
		dock_copy(network.details.iface, iface, sizeof(network.details.iface));
		dock_copy(network.details.type, tam_jtree_str(doc, "type", network.status.kind), sizeof(network.details.type));
		dock_copy(network.details.ip, tam_jtree_str(doc, "ip", ""), sizeof(network.details.ip));
		dock_copy(network.details.gateway, tam_jtree_str(doc, "gateway", ""), sizeof(network.details.gateway));
		dock_copy(network.details.ssid, tam_jtree_str(doc, "ssid", ""), sizeof(network.details.ssid));
		dock_copy(network.details.speed, tam_jtree_str(doc, "speed", ""), sizeof(network.details.speed));
		network.details.has_rx = tam_jtree_object_get(doc, "rx_bytes") != NULL;
		network.details.rx_bytes = tam_jtree_num(doc, "rx_bytes", 0);
		network.details.tx_bytes = tam_jtree_num(doc, "tx_bytes", 0);
		tam_jtree *rp = tam_jtree_object_get(doc, "router_ping_ms");
		if (rp) {
			network.details.has_router_key = true;
			if (tam_jtree_is_type(rp, TAM_JTREE_STRING))
				dock_copy(network.details.router_ping_raw, tam_jtree_get_string(rp),
					sizeof(network.details.router_ping_raw));
			else if (tam_jtree_is_type(rp, TAM_JTREE_DOUBLE) ||
				 tam_jtree_is_type(rp, TAM_JTREE_INT))
				snprintf(network.details.router_ping_raw, sizeof(network.details.router_ping_raw),
					"%g", tam_jtree_get_double(rp));
		}
		tam_jtree *ip = tam_jtree_object_get(doc, "internet_ping_ms");
		if (ip) {
			network.details.has_internet_key = true;
			if (tam_jtree_is_type(ip, TAM_JTREE_NULL))
				network.details.internet_ping_raw[0] = '\0';
			else if (tam_jtree_is_type(ip, TAM_JTREE_STRING))
				dock_copy(network.details.internet_ping_raw, tam_jtree_get_string(ip),
					sizeof(network.details.internet_ping_raw));
			else
				snprintf(network.details.internet_ping_raw, sizeof(network.details.internet_ping_raw),
					"%g", tam_jtree_get_double(ip));
		}
	}
	tam_jtree *b = tam_jtree_object_get(doc, "band");
	if (tam_jtree_is_type(b, TAM_JTREE_OBJECT)) {
		dock_copy(network.band.band, tam_jtree_str(b, "current", ""), sizeof(network.band.band));
		dock_copy(network.band.selected, tam_jtree_str(b, "selected", "auto"), sizeof(network.band.selected));
		tam_jtree *av = tam_jtree_object_get(b, "available");
		if (tam_jtree_is_type(av, TAM_JTREE_ARRAY)) {
			size_t n = tam_jtree_array_length(av);
			for (size_t i = 0; i < n && network.band.available_count < TAM_ARRAY_LEN(network.band.available); i++) {
				tam_jtree *item = tam_jtree_array_get_idx(av, i);
				if (!tam_jtree_is_type(item, TAM_JTREE_STRING))
					continue;
				dock_copy(network.band.available[network.band.available_count],
					tam_jtree_get_string(item), sizeof(network.band.available[0]));
				network.band.available_count++;
			}
		}
	}
	dock_copy(network.dns_provider, tam_jtree_str(doc, "dns", "DHCP"), sizeof(network.dns_provider));
	network.wifi_station = tam_jtree_get_boolean(tam_jtree_object_get(doc, "wifi_station")) ||
		tam_jtree_object_get(doc, "wifi_station") == NULL;
	tam_jtree *we = tam_jtree_object_get(doc, "wifi_enabled");
	network.wifi_enabled = we ? tam_jtree_get_boolean(we) : true;
	tam_jtree *nm = tam_jtree_object_get(doc, "nm_available");
	network.nm_available = nm ? tam_jtree_get_boolean(nm) : true;
	clear_wifi();
	if (!network.wifi_nets)
		network.wifi_nets = dock_list_new(free_wifi_net);
	tam_jtree *nets = tam_jtree_object_get(doc, "networks");
	if (tam_jtree_is_type(nets, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(nets);
		for (size_t i = 0; i < n && i < WIFI_LIST_LIMIT; i++) {
			tam_jtree *row = tam_jtree_array_get_idx(nets, i);
			if (!tam_jtree_is_type(row, TAM_JTREE_OBJECT))
				continue;
			struct wifi_net *net = calloc(1, sizeof(struct wifi_net));
			dock_copy(net->ssid, tam_jtree_str(row, "ssid", ""), sizeof(net->ssid));
			net->strength = (int)tam_jtree_num(row, "signal", 0);
			dock_copy(net->security, tam_jtree_str(row, "security", ""), sizeof(net->security));
			net->connected = tam_jtree_get_boolean(tam_jtree_object_get(row, "connected"));
			net->known = tam_jtree_get_boolean(tam_jtree_object_get(row, "known"));
			dock_list_add(network.wifi_nets, net);
		}
		dock_list_sort(network.wifi_nets, network_cmp_wifi);
	}
	network_apply_throughput(&network.details);
	network_apply_ping(&network.details);
	tam_jtree_put(doc);
	network_publish();
	return true;
}

/* ---------- live helpers ---------- */

static void poll_status(void);
static void wifi_display_name(char out[256], const uint8_t ssid[32], size_t len);

static void apply_wifi_link(void)
{
	if (strcmp(network.status.kind, "wifi") || !network.nm_iface[0] || strcmp(network.route_iface, network.nm_iface))
		return;
	for (size_t i = 0; network.wifi_nets && i < network.wifi_nets->len; ++i) {
		const struct wifi_net *net = network.wifi_nets->data[i];
		if (!net->connected)
			continue;
		wifi_display_name(network.status.label, net->ap.ssid, net->ap.ssid_len);
		network.status.strength = net->ap.strength;
		snprintf(network.status.frequency, sizeof network.status.frequency, "%u", net->ap.frequency);
		return;
	}
}

static void route_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_STATUS);
	if (!res)
		return;
	network.status_known = true;
	tam_jtree *routes = !res->exit_code && !res->truncated ?
		tam_jtree_parse_strict(res->stdout_buf, res->stdout_len, TAM_JTREE_ARRAY) : NULL;
	const char *iface = tam_jtree_str(tam_jtree_array_get_idx(routes, 0), "dev", "");
	memset(&network.status, 0, sizeof network.status);
	network.status.strength = -1;
	dock_copy(network.route_iface, iface, sizeof network.route_iface);
	if (network.route_iface[0] && !strchr(network.route_iface, '/')) {
		DOCK_OWNED(char) *wireless = dock_format("/sys/class/net/%s/wireless", network.route_iface);
		dock_copy(network.status.kind, wireless && !access(wireless, F_OK) ? "wifi" : "ethernet",
			sizeof network.status.kind);
		dock_copy(network.status.label, network.route_iface, sizeof network.status.label);
		apply_wifi_link();
	} else {
		dock_copy(network.status.kind, "disconnected", sizeof network.status.kind);
		memset(&network.details, 0, sizeof network.details);
		network_apply_throughput(NULL);
		network_apply_ping(NULL);
	}
	tam_jtree_put(routes);
	network_publish();
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

static void status_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_STATUS);
	if (!res || res->exit_code != 0 || !res->stdout_buf)
		return;
	DOCK_OWNED(char) *raw = strndup(res->stdout_buf, res->stdout_len);
	network_parse_status(raw, &network.status);
	network.status_known = true;
	if (!strcmp(network.status.kind, "disconnected")) {
		memset(&network.details, 0, sizeof(network.details));
		network_apply_throughput(NULL);
		network_apply_ping(NULL);
	}
	network_publish();
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

static void details_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_DETAILS);
	if (!res)
		return;
	DOCK_OWNED(char) *raw = res->stdout_buf ?
		strndup(res->stdout_buf, res->stdout_len) : dock_duplicate("");
	struct details_info next;
	network_parse_details(raw, &next);
	bool band_busy = network.open_panel && network.open_panel->pending_band[0];
	if (band_busy && !next.present)
		return;
	network.details = next;
	dock_copy(network.route_iface, network.details.iface, sizeof network.route_iface);
	if (network.details.present) {
		if (!strcmp(network.details.type, "wifi") || !strcmp(network.details.type, "ethernet"))
			dock_copy(network.status.kind, network.details.type, sizeof(network.status.kind));
		if (network.details.ssid[0])
			dock_copy(network.status.label, network.details.ssid, sizeof(network.status.label));
		else if (network.details.iface[0])
			dock_copy(network.status.label, network.details.iface, sizeof(network.status.label));
	} else if (!band_busy) {
		dock_copy(network.status.kind, "disconnected", sizeof(network.status.kind));
		network.status.label[0] = '\0';
		network.status.strength = -1;
	}
	apply_wifi_link();
	network_apply_throughput(&network.details);
	network_apply_ping(&network.details);
	network_publish();
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

void network_band_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_BAND);
	if (!res || res->exit_code != 0)
		return;
	DOCK_OWNED(char) *raw = res->stdout_buf ?
		strndup(res->stdout_buf, res->stdout_len) : dock_duplicate("");
	if (!*raw)
		return;
	network_parse_band_status(raw, &network.band);
	if (network.open_panel && network.open_panel->pending_band[0] &&
	    !strcmp(network.open_panel->pending_band, network.band.selected))
		network.open_panel->pending_band[0] = '\0';
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

void network_dns_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_DNS);
	if (!res || res->exit_code != 0 || !res->stdout_buf)
		return;
	DOCK_OWNED(char) *raw = strndup(res->stdout_buf, res->stdout_len);
	dock_strip(raw);
	if (*raw)
		dock_copy(network.dns_provider, raw, sizeof(network.dns_provider));
	if (network.open_panel && network.open_panel->pending_dns[0])
		network.open_panel->pending_dns[0] = '\0';
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

static void wifi_display_name(char out[256], const uint8_t ssid[32], size_t len)
{
	char candidate[33] = {0};
	memcpy(candidate, ssid, len);
	bool plain = strlen(candidate) == len && dbus_validate_utf8(candidate, NULL);
	for (size_t i = 0; plain && i < len; ++i)
		plain = ssid[i] >= 0x20 && ssid[i] != 0x7f && ssid[i] != '\\';
	if (plain) {
		strcpy(out, candidate);
		return;
	}
	for (size_t i = 0; i < len; ++i)
		snprintf(out + 4 * i, 5, "\\x%02x", ssid[i]);
}

static void wifi_changed(const struct dock_wifi_state *state)
{
	network.nm_available = state->available;
	network.wifi_station = state->station;
	network.wifi_enabled = state->radio;
	dock_copy(network.nm_iface, state->interface, sizeof network.nm_iface);
	dock_list *next = dock_list_new(free_wifi_net);
	static const char *const security[] = {
		[DOCK_WIFI_OPEN] = "open", [DOCK_WIFI_OWE] = "OWE",
		[DOCK_WIFI_PSK] = "WPA-PSK", [DOCK_WIFI_SAE] = "SAE", [DOCK_WIFI_OTHER] = "Secured"
	};
	for (size_t i = 0; i < state->count; ++i) {
		const struct dock_wifi_ap *ap = &state->aps[i];
		struct wifi_net *net = calloc(1, sizeof(struct wifi_net));
		net->ap = *ap;
		net->strength = ap->strength;
		net->connected = ap->connected;
		net->known = ap->profile[0] || ap->connected;
		strcpy(net->security, security[ap->security]);
		wifi_display_name(net->ssid, ap->ssid, ap->ssid_len);
		for (size_t j = 0; j < state->count; ++j) {
			if (i != j && state->aps[j].ssid_len == ap->ssid_len &&
			    !memcmp(state->aps[j].ssid, ap->ssid, ap->ssid_len)) {
				size_t len = strlen(net->ssid);
				snprintf(net->ssid + len, sizeof net->ssid - len, " (%s)", net->security);
				break;
			}
		}
		dock_list_add(next, net);
	}
	DOCK_CLEAR(&network.wifi_nets, dock_list_free);
	network.wifi_nets = next;
	dock_list_sort(network.wifi_nets, network_cmp_wifi);
	apply_wifi_link();
	network_publish();
	if (network.open_panel && !network.open_panel->pass_entry)
		network_render_panel();
}

void network_wifi_action_done(bool success)
{
	if (network.open_panel && network.open_panel->action_kind[0]) {
		if (!success) {
			dock_copy(network.open_panel->failure_key, network.open_panel->action_key,
				sizeof(network.open_panel->failure_key));
			dock_copy(network.open_panel->failure_reason, "Connection failed",
				sizeof(network.open_panel->failure_reason));
		} else {
			network.open_panel->failure_key[0] = 0;
			network.open_panel->failure_reason[0] = 0;
			network.open_panel->password_key[0] = 0;
		}
		network.open_panel->action_key[0] = 0;
		network.open_panel->action_kind[0] = 0;
	}
	poll_status();
	if (network.open_panel)
		network_render_panel();
}

void network_qr_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	clear_job(JOB_QR);
	network_free_qr();
	if (!res || res->exit_code != 0 || !res->stdout_buf)
		return;
	DOCK_OWNED(char) *raw = strndup(res->stdout_buf, res->stdout_len);
	DOCK_OWNED(string_list) lines = dock_split(raw, "\n", -1);
	dock_list *rows = dock_list_new(NULL);
	for (size_t i = 0; lines[i]; i++) {
		if (dock_has_prefix(lines[i], "meta\t")) {
			DOCK_OWNED(string_list) parts = dock_split(lines[i], "\t", 4);
			if (parts[1])
				dock_copy(network.qr.meta_iface, parts[1], sizeof(network.qr.meta_iface));
			if (parts[2])
				dock_copy(network.qr.meta_security, parts[2], sizeof(network.qr.meta_security));
			if (parts[3])
				dock_copy(network.qr.meta_ssid, parts[3], sizeof(network.qr.meta_ssid));
			continue;
		}
		if (!*lines[i])
			continue;
		bool bits = true;
		for (const char *p = lines[i]; *p; p++)
			if (*p != '0' && *p != '1') {
				bits = false;
				break;
			}
		if (!bits)
			continue;
		dock_list_add(rows, dock_duplicate(lines[i]));
		if (!network.qr.cols)
			network.qr.cols = strlen(lines[i]);
	}
	network.qr.rows_n = rows->len;
	network.qr.rows = (char **)dock_list_take(rows);
	if (network.open_panel) {
		network.open_panel->show_qr = network.qr.rows_n > 0;
		network_render_panel();
	}
}

void network_speed_done(tam_exec_result_t *res, void *data)
{
	const char *which = data;
	clear_job(JOB_SPEED);
	if (network.open_panel)
		network.open_panel->speed_running = false;
	if (!res || !res->stdout_buf || !network.open_panel)
		return;
	DOCK_OWNED(char) *raw = strndup(res->stdout_buf, res->stdout_len);
	dock_strip(raw);
	/* last numeric line */
	DOCK_OWNED(string_list) lines = dock_split(raw, "\n", -1);
	double last = NAN;
	for (size_t i = 0; lines[i]; i++) {
		if (!*lines[i])
			continue;
		char *end = NULL;
		double v = strtod(lines[i], &end);
		if (end != lines[i] && isfinite(v))
			last = v;
	}
	if (!isfinite(last))
		return;
	if (which && !strcmp(which, "up")) {
		network.open_panel->speed_up = last;
		network.open_panel->speed_has_up = true;
	} else {
		network.open_panel->speed_down = last;
		network.open_panel->speed_has_down = true;
	}
	network_render_panel();
}

bool network_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms, const void *input, size_t input_len)
{
	if (network.jobs[kind] || network.offline)
		return false;
	bump_spawn();
	DOCK_OWNED(string_list) env = network_closed_env_argv();
	dock_list *argv = dock_list_new(NULL);
	for (size_t i = 0; env[i]; i++)
		dock_list_add(argv, env[i]);
	for (size_t i = 0; argv_tail[i]; i++)
		dock_list_add(argv, (char *)argv_tail[i]);
	dock_list_add(argv, NULL);
	tam_exec_opts_t opts = {
		.timeout_ms = timeout_ms,
		.max_output = OUTPUT_LIMIT,
		.input = input,
		.input_len = input_len
	};
	network.jobs[kind] = tam_exec_start(atom_main_loop(), (const char *const *)argv->data,
		&opts, done, data);
	dock_list_free(argv);
	return network.jobs[kind] != NULL;
}

static void poll_status(void)
{
	if (network.offline || !network.enabled)
		return;
	if (network.nm_available) {
		const char *route[] = { "/sbin/ip", "-j", "route", "get", "1.1.1.1", NULL };
		network_start_helper(JOB_STATUS, route, route_done, NULL, 3000, NULL, 0);
		return;
	}
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-status");
	const char *argv[] = { helper ? helper : "tam-network-status", NULL };
	network_start_helper(JOB_STATUS, argv, status_done, NULL, 5000, NULL, 0);
}

static void poll_details(void)
{
	if (network.offline || !network.enabled)
		return;
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-status");
	const char *argv[] = { helper ? helper : "tam-network-status", "--verbose", NULL };
	network_start_helper(JOB_DETAILS, argv, details_done, NULL, 4000, NULL, 0);
}

static void poll_band(void)
{
	if (network.offline || !network.enabled)
		return;
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-band");
	const char *argv[] = { helper ? helper : "tam-network-band", NULL };
	network_start_helper(JOB_BAND, argv, network_band_done, NULL, 4000, NULL, 0);
}

static void poll_dns(void)
{
	if (network.offline || !network.enabled)
		return;
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-dns");
	const char *argv[] = { helper ? helper : "tam-dns", NULL };
	network_start_helper(JOB_DNS, argv, network_dns_done, NULL, 4000, NULL, 0);
}

static void poll_wifi_list(bool rescan)
{
	if (!network.offline && network.enabled)
		network_bus_refresh(rescan);
}

static bool status_tick(void *unused)
{
	(void)unused;
	if (!network.enabled)
		return false;
	if (network.offline) {
		load_fixture();
		return true;
	}
	poll_status();
	return true;
}

static bool details_tick(void *unused)
{
	(void)unused;
	if (!network.open_panel)
		return false;
	if (network.offline) {
		load_fixture();
		network_render_panel();
		return true;
	}
	poll_details();
	poll_dns();
	poll_wifi_list(false);
	return true;
}

static bool band_tick(void *unused)
{
	(void)unused;
	if (!network.open_panel)
		return false;
	if (!network.offline)
		poll_band();
	return true;
}

static void panel_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct panel_view *view = data;
	if (view->details_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->details_timer);
	if (view->band_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->band_timer);
	if (view->phrase_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->phrase_timer);
	if (network.open_panel == view)
		network.open_panel = NULL;
	free(view);
}

bool network_panel(atom_widget *parent, void (*close_cb)(void))
{
	if (!parent) {
		if (network.open_panel)
			network_render_panel();
		return network.open_panel != NULL;
	}
	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root)
		return false;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 0);
	struct panel_view *view = calloc(1, sizeof(struct panel_view));
	view->root = root;
	view->close_cb = close_cb;
	if (atom_on(root, ATOM_DESTROY, panel_destroyed, view) != 0) {
		free(view);
		atom_del(root);
		return false;
	}
	network.open_panel = view;
	if (network.offline)
		load_fixture();
	else {
		poll_details();
		poll_band();
		poll_dns();
			poll_wifi_list(true);
	}
	network_render_panel();
	view->details_timer = atom_loop_timer(atom_main_loop(), DETAILS_POLL_MS, details_tick, NULL);
	view->band_timer = atom_loop_timer(atom_main_loop(), BAND_POLL_MS, band_tick, NULL);
	view->phrase_timer = atom_loop_timer(atom_main_loop(), PHRASE_MS, network_phrase_tick, NULL);
	return true;
}

/* ---------- public API ---------- */

void network_refresh(void)
{
	if (network.offline) {
		load_fixture();
	} else {
		poll_status();
		if (network.open_panel) {
			poll_details();
			poll_band();
			poll_wifi_list(true);
		}
	}
	if (network.open_panel)
		network_render_panel();
}

bool network_down(void)
{
	return network.enabled && network.status_known && !strcmp(network.status.kind, "disconnected");
}

const char *network_label(void)
{
	if (!network.glyph_buf[0])
		dock_copy(network.glyph_buf, NETWORK_GLYPH_DISCONNECTED, sizeof(network.glyph_buf));
	return network.glyph_buf;
}

const char *network_tooltip(void)
{
	return network.tooltip ? network.tooltip : "Disconnected\n\ntamlinux.network v" NETWORK_VERSION;
}

void network_update(tam_jtree *settings, bool active)
{
	(void)settings;
	bool was = network.enabled;
	network.enabled = active;
	network.offline = dock_strcmp(getenv("TAMLINUX_NETWORK_OFFLINE"), "1") == 0;
	if (network.enabled && !network.offline)
		network_bus_start(wifi_changed);
	else
		network_bus_stop();
	if (!network.enabled) {
		if (network.status_timer) {
			atom_loop_timer_cancel(atom_main_loop(), network.status_timer);
			network.status_timer = 0;
		}
		for (int i = 0; i <= JOB_SPEED; i++)
			clear_job(i);
		return;
	}
	if (!was) {
		if (network.offline) {
			load_fixture();
		} else {
			poll_status();
			if (!network.status_timer && atom_main_loop())
				network.status_timer = atom_loop_timer(atom_main_loop(), STATUS_POLL_MS,
					status_tick, NULL);
		}
	}
}

void network_start(void (*changed)(void))
{
	network.nm_available = network.status_known = false;
	network.nm_iface[0] = network.route_iface[0] = 0;
	network.changed_cb = changed;
	network.offline = dock_strcmp(getenv("TAMLINUX_NETWORK_OFFLINE"), "1") == 0;
	network.spawn_count_env = dock_duplicate(getenv("TAMLINUX_NETWORK_SPAWN_COUNT"));
	memset(&network.status, 0, sizeof(network.status));
	dock_copy(network.status.kind, "disconnected", sizeof(network.status.kind));
	network.status.strength = -1;
	dock_copy(network.dns_provider, "DHCP", sizeof(network.dns_provider));
	dock_copy(network.band.selected, "auto", sizeof(network.band.selected));
	dock_copy(network.glyph_buf, NETWORK_GLYPH_DISCONNECTED, sizeof(network.glyph_buf));
	if (!network.wifi_nets)
		network.wifi_nets = dock_list_new(free_wifi_net);
	if (network.offline)
		load_fixture();
	else
		network_publish();
}

void network_stop(void)
{
	network_bus_stop();
	if (network.status_timer) {
		atom_loop_timer_cancel(atom_main_loop(), network.status_timer);
		network.status_timer = 0;
	}
	for (int i = 0; i <= JOB_SPEED; i++)
		clear_job(i);
	DOCK_CLEAR(&network.wifi_nets, dock_list_free);
	network_free_qr();
	DOCK_CLEAR(&network.tooltip, free);
	DOCK_CLEAR(&network.spawn_count_env, free);
	network.changed_cb = NULL;
	network.enabled = false;
	network.open_panel = NULL;
	memset(&network.status, 0, sizeof(network.status));
	memset(&network.details, 0, sizeof(network.details));
}
