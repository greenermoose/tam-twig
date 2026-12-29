/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "network-private.h"

static const char *const phrases[] = {
	"Wiring bits", "Handling packets", "Sorting frames", "Hauling bytes",
	"Routing crumbs", "Counting collisions", "Bending light"
};

/* ---------- panel actions ---------- */

static void free_copy_text(atom_widget *widget, void *data)
{
	(void)widget;
	free(data);
}

static void copy_clicked(atom_widget *button, void *unused)
{
	(void)unused;
	const char *text = atom_data_get(button);
	if (text && *text && strcmp(text, "--") != 0)
		atom_clipboard_set(button, text);
}

static atom_widget *detail_row(atom_widget *parent, const char *label, const char *value,
	bool urgent, bool copyable)
{
	atom_widget *row = atom_box_add(parent, ATOM_HORIZONTAL);
	if (!row)
		return NULL;
	atom_box_padding_set(row, 0);
	atom_widget *lbl = atom_label_add(row, label);
	atom_expand(lbl, 1, 0);
	atom_style(lbl, "muted");
	const char *text = value && *value ? value : "--";
	atom_widget *val = atom_button_add(row, text);
	if (val) {
		atom_style(val, urgent ? "danger" : "flat");
		if (copyable) {
			char *copy = dock_duplicate(text);
			atom_data_set(val, copy);
			atom_on(val, ATOM_DESTROY, free_copy_text, copy);
			atom_on(val, ATOM_CLICKED, copy_clicked, NULL);
		}
	}
	return val;
}

static void free_ssid(atom_widget *widget, void *data)
{
	(void)widget;
	free(data);
}

static void set_band(atom_widget *button, void *data)
{
	(void)button;
	const char *choice = data;
	if (!choice || network.offline)
		return;
	if (network.open_panel)
		dock_copy(network.open_panel->pending_band, choice, sizeof(network.open_panel->pending_band));
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-band");
	const char *argv[] = { helper ? helper : "tam-network-band", choice, NULL };
	network_start_helper(JOB_BAND, argv, network_band_done, NULL, 20000, NULL, 0);
	if (network.open_panel)
		network_render_panel();
}

static void set_dns(atom_widget *button, void *data)
{
	(void)button;
	const char *provider = data;
	if (!provider)
		return;
	if (!strcmp(provider, "Custom")) {
		DOCK_OWNED(char) *helper = dock_tam_helper("tam-launch-terminal");
		DOCK_OWNED(char) *dns = dock_tam_helper("tam-dns");
		const char *argv[] = {
			helper ? helper : "tam-launch-terminal",
			dns ? dns : "tam-dns", "Custom", NULL
		};
		tam_spawn_detached(argv);
		return;
	}
	if (network.offline) {
		dock_copy(network.dns_provider, provider, sizeof(network.dns_provider));
		if (network.open_panel)
			network_render_panel();
		return;
	}
	if (network.open_panel)
		dock_copy(network.open_panel->pending_dns, provider, sizeof(network.open_panel->pending_dns));
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-dns");
	const char *argv[] = { helper ? helper : "tam-dns", provider, NULL };
	network_start_helper(JOB_DNS, argv, network_dns_done, NULL, 10000, NULL, 0);
	if (network.open_panel)
		network_render_panel();
}

static void toggle_radio(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (network.offline) {
		network.wifi_enabled = !network.wifi_enabled;
		if (network.open_panel)
			network_render_panel();
		return;
	}
	if (!network_bus_toggle(!network.wifi_enabled))
		atom_tooltip_show(button, "Wi-Fi radio is unavailable");
}

static void show_qr_clicked(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (network.offline) {
		if (network.open_panel) {
			network.open_panel->show_qr = true;
			network_render_panel();
		}
		return;
	}
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-qr");
	const char *argv[] = { helper ? helper : "tam-network-qr", "--meta", NULL };
	network_start_helper(JOB_QR, argv, network_qr_done, NULL, 10000, NULL, 0);
}

static void run_speed(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (!network.open_panel || network.open_panel->speed_running)
		return;
	if (network.offline) {
		network.open_panel->speed_down = 94.2;
		network.open_panel->speed_up = 21.5;
		network.open_panel->speed_has_down = network.open_panel->speed_has_up = true;
		network_render_panel();
		return;
	}
	network.open_panel->speed_running = true;
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-network-speedtest");
	const char *argv[] = { helper ? helper : "tam-network-speedtest", "down", NULL };
	network_start_helper(JOB_SPEED, argv, network_speed_done, (void *)"down", 60000, NULL, 0);
	network_render_panel();
}

void network_show_qr(void)
{
	show_qr_clicked(NULL, NULL);
}

void network_speed_test(void)
{
	run_speed(NULL, NULL);
}

static void hide_qr(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (network.open_panel) {
		network.open_panel->show_qr = false;
		network_free_qr();
		network_render_panel();
	}
}

static void draw_qr(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	(void)canvas;
	(void)data;
	atom_draw_clear(s, area);
	if (!network.qr.rows_n || !network.qr.cols)
		return;
	int cell = QR_CELL;
	int ox = area.x + (area.w - (int)network.qr.cols * cell) / 2;
	int oy = area.y + (area.h - (int)network.qr.rows_n * cell) / 2;
	atom_color black = ATOM_RGB(0, 0, 0);
	atom_color white = ATOM_RGB(255, 255, 255);
	atom_draw_fill(s, area, white);
	for (size_t y = 0; y < network.qr.rows_n; y++) {
		const char *row = network.qr.rows[y];
		for (size_t x = 0; x < network.qr.cols && row[x]; x++) {
			if (row[x] != '1')
				continue;
			atom_draw_fill(s, (struct atom_rect){
				ox + (int)x * cell, oy + (int)y * cell, cell, cell
			}, black);
		}
	}
}

static const char *wifi_key(const struct wifi_net *net)
{
	return net->ap.path[0] ? net->ap.path : net->ssid;
}

static void wifi_connect(atom_widget *button, void *data)
{
	(void)button;
	char *ssid = data;
	if (!ssid || !network.open_panel || network.open_panel->action_kind[0])
		return;
	struct wifi_net *target = NULL;
	for (size_t i = 0; network.wifi_nets && i < network.wifi_nets->len; i++) {
		struct wifi_net *n = (network.wifi_nets)->data[i];
		if (!strcmp(wifi_key(n), ssid)) {
			target = n;
			break;
		}
	}
	if (!target)
		return;
	if (target->connected) {
		dock_copy(network.open_panel->action_key, ssid, sizeof(network.open_panel->action_key));
		dock_copy(network.open_panel->action_kind, "disconnect", sizeof(network.open_panel->action_kind));
		if (network.offline) {
			target->connected = false;
			network.open_panel->action_kind[0] = '\0';
			network_render_panel();
			return;
		}
		if (!network_bus_action(&target->ap, "disconnect", NULL, network_wifi_action_done))
			network_wifi_action_done(false);
		else
			network_render_panel();
		return;
	}
	bool needs = network_requires_credentials(target->security);
	if (needs && !target->known && strcmp(network.open_panel->password_key, ssid) != 0) {
		dock_copy(network.open_panel->password_key, ssid, sizeof(network.open_panel->password_key));
		network_render_panel();
		return;
	}
	dock_copy(network.open_panel->action_key, ssid, sizeof(network.open_panel->action_key));
	dock_copy(network.open_panel->action_kind, "connect", sizeof(network.open_panel->action_kind));
	if (network.offline) {
		for (size_t i = 0; i < network.wifi_nets->len; i++)
			((struct wifi_net *)(network.wifi_nets)->data[i])->connected = false;
		target->connected = true;
		target->known = true;
		dock_copy(network.status.kind, "wifi", sizeof(network.status.kind));
		dock_copy(network.status.label, target->ssid, sizeof(network.status.label));
		network.open_panel->action_kind[0] = '\0';
		network.open_panel->password_key[0] = '\0';
		network_publish();
		network_render_panel();
		return;
	}
	const char *password = network.open_panel->pass_entry ?
		atom_entry_text_get(network.open_panel->pass_entry) : NULL;
	bool started = network_bus_action(&target->ap, "connect", password, network_wifi_action_done);
	if (network.open_panel->pass_entry)
		atom_entry_text_set(network.open_panel->pass_entry, "");
	if (!started)
		network_wifi_action_done(false);
	else
		network_render_panel();
}

static void wifi_forget(atom_widget *button, void *data)
{
	(void)button;
	char *ssid = data;
	if (!ssid || !network.open_panel || network.open_panel->action_kind[0])
		return;
	dock_copy(network.open_panel->action_key, ssid, sizeof(network.open_panel->action_key));
	dock_copy(network.open_panel->action_kind, "forget", sizeof(network.open_panel->action_kind));
	if (network.offline) {
		for (size_t i = 0; network.wifi_nets && i < network.wifi_nets->len; ) {
			struct wifi_net *n = (network.wifi_nets)->data[i];
			if (!strcmp(n->ssid, ssid) && n->known && !n->connected)
				dock_list_remove_at(network.wifi_nets, i);
			else
				i++;
		}
		network.open_panel->action_kind[0] = '\0';
		network_render_panel();
		return;
	}
	for (size_t i = 0; network.wifi_nets && i < network.wifi_nets->len; ++i) {
		struct wifi_net *net = (network.wifi_nets)->data[i];
		if (!strcmp(wifi_key(net), ssid) && network_bus_action(&net->ap,
		    "forget", NULL, network_wifi_action_done)) {
			network_render_panel();
			return;
		}
	}
	network_wifi_action_done(false);
}

static void confirm_password(atom_widget *button, void *unused)
{
	(void)unused;
	if (!network.open_panel || !network.open_panel->password_key[0])
		return;
	wifi_connect(button, network.open_panel->password_key);
}

static void cancel_password(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (!network.open_panel)
		return;
	network.open_panel->password_key[0] = '\0';
	if (network.open_panel->pass_entry)
		atom_entry_text_set(network.open_panel->pass_entry, "");
	if (network.open_panel->ident_entry)
		atom_entry_text_set(network.open_panel->ident_entry, "");
	network_render_panel();
}

bool network_phrase_tick(void *unused)
{
	(void)unused;
	if (!network.open_panel)
		return false;
	network.open_panel->phrase_index++;
	if (network.open_panel->phrase_label && strcmp(network.status.kind, "disconnected") != 0) {
		DOCK_OWNED(char) *phrase = dock_duplicate(
			phrases[network.open_panel->phrase_index % TAM_ARRAY_LEN(phrases)]);
		for (char *p = phrase; *p; p++)
			*p = (char)ascii_upper(*p);
		atom_label_text_set(network.open_panel->phrase_label, phrase);
	}
	return true;
}

void network_render_panel(void)
{
	if (!network.open_panel)
		return;
	network.open_panel->pass_entry = NULL;
	network.open_panel->ident_entry = NULL;
	atom_del(network.open_panel->content);
	network.open_panel->content = atom_box_add(network.open_panel->root, ATOM_VERTICAL);
	if (!network.open_panel->content)
		return;
	atom_expand(network.open_panel->content, 1, 1);
	atom_box_padding_set(network.open_panel->content, 0);
	atom_box_spacing_set(network.open_panel->content, 8);
	atom_widget *scroller = atom_scroller_add(network.open_panel->content);
	if (!scroller)
		return;
	atom_expand(scroller, 1, 1);
	atom_scroller_keyboard_set(scroller, true);
	atom_widget *col = atom_box_add(scroller, ATOM_VERTICAL);
	if (!col)
		return;
	atom_box_padding_set(col, 4);
	atom_box_spacing_set(col, 8);
	atom_min_size(col, 420, 0);

	bool connected = strcmp(network.status.kind, "disconnected") != 0 &&
		(network.details.present || network.status.label[0]);
	bool is_wifi = !strcmp(network.status.kind, "wifi");
	bool is_eth = !strcmp(network.status.kind, "ethernet");
	bool band_busy = network.open_panel->pending_band[0] != '\0';
	const char *band_effective = band_busy ? network.open_panel->pending_band : network.band.selected;
	bool band_pinned = band_effective && strcmp(band_effective, "auto") != 0;
	bool can_band = (is_wifi || band_busy) &&
		(network.band.available_count > 1 || band_pinned);
	bool can_share = is_wifi && network.details.present;
	bool can_speed = network.details.present || (connected && network.status.label[0]);
	bool can_toggle = network.nm_available && network.wifi_station;

	/* Hero */
	atom_widget *hero = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(hero, 0);
	atom_box_spacing_set(hero, 12);
	atom_widget *icon = atom_label_add(hero, network_label());
	if (!network.nm_available)
		atom_style(icon, "muted");
	else
		atom_style(icon, "title");
	atom_widget *hero_text = atom_box_add(hero, ATOM_VERTICAL);
	atom_expand(hero_text, 1, 0);
	atom_box_padding_set(hero_text, 0);
	atom_box_spacing_set(hero_text, 2);

	DOCK_OWNED(char) *title = NULL;
	if (!connected) {
		title = dock_duplicate(network.details.iface[0] ? network.details.iface : "Disconnected");
	} else if (is_eth) {
		DOCK_OWNED(char) *spd = network_format_header_speed(network.details.speed);
		const char *name = network.details.iface[0] ? network.details.iface :
			(network.status.label[0] ? network.status.label : "Ethernet");
		title = (spd && *spd) ? dock_format("%s (%s)", name, spd) : dock_duplicate(name);
	} else {
		title = dock_duplicate(network.details.ssid[0] ? network.details.ssid :
			(network.status.label[0] ? network.status.label : "Wi-Fi"));
	}
	atom_widget *title_l = atom_label_add(hero_text, title);
	atom_style(title_l, "title");

	DOCK_OWNED(char) *meta = NULL;
	if (!connected) {
		meta = dock_duplicate("NOT CONNECTED");
	} else {
		meta = dock_duplicate(phrases[network.open_panel->phrase_index % TAM_ARRAY_LEN(phrases)]);
		for (char *p = meta; *p; p++)
			*p = (char)ascii_upper(*p);
	}
	network.open_panel->phrase_label = atom_label_add(hero_text, meta);
	atom_style(network.open_panel->phrase_label, "muted");

	atom_widget *actions = atom_box_add(hero, ATOM_HORIZONTAL);
	atom_box_padding_set(actions, 0);
	atom_box_spacing_set(actions, 4);
	if (can_share) {
		atom_widget *qr_btn = dock_button_add(actions, "\xf3\xb0\x90\xb2", show_qr_clicked, NULL);
		if (qr_btn)
			atom_tooltip_set(qr_btn, "Show QR code");
	}
	if (can_speed) {
		atom_widget *sp = dock_button_add(actions, "\xf3\xb0\x93\x85", run_speed, NULL);
		if (sp)
			atom_tooltip_set(sp, "Run a speed test");
	}
	if (can_toggle) {
		atom_widget *tog = dock_button_add(actions, network.wifi_enabled ? "Wi-Fi on" : "Wi-Fi off",
			toggle_radio, NULL);
		if (tog)
			atom_tooltip_set(tog, network.wifi_enabled ? "Turn Wi-Fi off" : "Turn Wi-Fi on");
	}

	if (network.open_panel->show_qr) {
		atom_separator_add(col);
		atom_widget *qh = atom_label_add(col, network.qr.meta_ssid[0] ? network.qr.meta_ssid : "Wi-Fi QR");
		atom_style(qh, "heading");
		int side = (int)(network.qr.cols ? network.qr.cols : 33) * QR_CELL + 16;
		atom_widget *canvas = atom_canvas_add(col, draw_qr, NULL);
		if (canvas)
			atom_min_size(canvas, side, side);
		dock_button_add(col, "Hide QR", hide_qr, NULL);
	}

	if (network.open_panel->speed_has_down || network.open_panel->speed_has_up || network.open_panel->speed_running) {
		atom_separator_add(col);
		atom_widget *sh = atom_label_add(col, "SPEED TEST");
		atom_style(sh, "heading");
		if (network.open_panel->speed_running)
			atom_label_add(col, "Running…");
		if (network.open_panel->speed_has_down) {
			DOCK_OWNED(char) *d = dock_format("Download %.1f Mbps", network.open_panel->speed_down);
			atom_label_add(col, d);
		}
		if (network.open_panel->speed_has_up) {
			DOCK_OWNED(char) *u = dock_format("Upload %.1f Mbps", network.open_panel->speed_up);
			atom_label_add(col, u);
		}
	}

	/* Details */
	if (network.details.present) {
		atom_separator_add(col);
		atom_widget *grid = atom_box_add(col, ATOM_HORIZONTAL);
		atom_box_padding_set(grid, 0);
		atom_box_spacing_set(grid, 16);
		atom_widget *left = atom_box_add(grid, ATOM_VERTICAL);
		atom_expand(left, 1, 0);
		atom_box_padding_set(left, 0);
		atom_box_spacing_set(left, 3);
		atom_widget *right = atom_box_add(grid, ATOM_VERTICAL);
		atom_expand(right, 1, 0);
		atom_box_padding_set(right, 0);
		atom_box_spacing_set(right, 3);

		DOCK_OWNED(char) *ping = network_format_ping_latency(network.internet_latency, network.has_internet_ping);
		DOCK_OWNED(char) *loss = network_format_packet_loss(network.packet_loss, network.has_internet_ping);
		DOCK_OWNED(char) *rxr = network.has_transfer_stats ? network_format_rate(network.download_rate) : dock_duplicate("--");
		DOCK_OWNED(char) *txr = network.has_transfer_stats ? network_format_rate(network.upload_rate) : dock_duplicate("--");
		DOCK_OWNED(char) *rxb = network.has_transfer_stats ? network_format_bytes(network.details.rx_bytes) : dock_duplicate("--");
		DOCK_OWNED(char) *txb = network.has_transfer_stats ? network_format_bytes(network.details.tx_bytes) : dock_duplicate("--");
		bool loss_urgent = network.has_internet_ping && network.packet_loss > 0;
		detail_row(left, "Ping", ping, false, false);
		detail_row(left, "Packet Loss", loss, loss_urgent, false);
		detail_row(left, "Receiving", rxr, false, false);
		detail_row(left, "Sending", txr, false, false);
		detail_row(right, "Downloaded", rxb, false, false);
		detail_row(right, "Uploaded", txb, false, false);
		detail_row(right, "IP Address", network.details.ip[0] ? network.details.ip : "--", false, true);
		detail_row(right, "Gateway", network.details.gateway[0] ? network.details.gateway : "--", false, true);
	}

	/* Band */
	if (can_band) {
		atom_separator_add(col);
		DOCK_OWNED(char) *btitle = network_band_section_title(band_effective, network.band.band);
		atom_widget *bh = atom_label_add(col, btitle);
		atom_style(bh, "heading");
		atom_widget *brows = atom_box_add(col, ATOM_HORIZONTAL);
		atom_box_padding_set(brows, 0);
		atom_box_spacing_set(brows, 6);
		atom_widget *auto_btn = dock_button_add(brows, "AUTOMATIC", set_band, (void *)"auto");
		if (auto_btn) {
			atom_style(auto_btn, !band_pinned ? "accent" : "flat");
			DOCK_OWNED(char) *tip = network_band_tooltip("auto");
			atom_tooltip_set(auto_btn, tip);
		}
		if (band_pinned) {
			for (size_t i = 0; i < network.band.available_count; i++) {
				DOCK_OWNED(char) *lab = network_band_label(network.band.available[i]);
				atom_widget *pill = dock_button_add(brows, lab, set_band,
					(void *)network.band.available[i]);
				if (pill) {
					bool sel = !strcmp(band_effective, network.band.available[i]);
					bool live = !strcmp(network.band.band, network.band.available[i]);
					atom_style(pill, sel ? "accent" : (live ? "flat" : "flat"));
					DOCK_OWNED(char) *tip = network_band_tooltip(network.band.available[i]);
					atom_tooltip_set(pill, tip);
				}
			}
		}
	}

	/* DNS */
	atom_separator_add(col);
	atom_widget *dh = atom_label_add(col, "DNS PROVIDER");
	atom_style(dh, "heading");
	atom_widget *drow = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(drow, 0);
	atom_box_spacing_set(drow, 6);
	const char *providers[] = { "DHCP", "Cloudflare", "Google", "Custom" };
	const char *active_dns = network.open_panel->pending_dns[0] ? network.open_panel->pending_dns : network.dns_provider;
	for (size_t i = 0; i < TAM_ARRAY_LEN(providers); i++) {
		atom_widget *btn = dock_button_add(drow, providers[i], set_dns, (void *)providers[i]);
		if (btn) {
			atom_expand(btn, 1, 0);
			atom_style(btn, dock_ascii_compare(active_dns, providers[i]) == 0 ?
				"accent" : "flat");
		}
	}

	/* Wi-Fi list */
	if (network.wifi_station) {
		atom_separator_add(col);
		atom_widget *wh = atom_label_add(col,
			network_bus_scanning() ? "SCANNING WI-FI…" : "WI-FI NETWORKS");
		atom_style(wh, "heading");
		if (network.wifi_nets) {
			for (size_t i = 0; i < network.wifi_nets->len; i++) {
				struct wifi_net *net = (network.wifi_nets)->data[i];
				const char *sec = network_wifi_section_title(network.wifi_nets, i);
				if (*sec) {
					atom_widget *st = atom_label_add(col, sec);
					atom_style(st, "muted");
				}
				atom_widget *row = atom_box_add(col, ATOM_HORIZONTAL);
				atom_box_padding_set(row, 0);
				atom_box_spacing_set(row, 8);
				atom_widget *sig = atom_label_add(row, network_wifi_icon_for(net->strength));
				(void)sig;
				atom_widget *text = atom_box_add(row, ATOM_VERTICAL);
				atom_expand(text, 1, 0);
				atom_box_padding_set(text, 0);
				atom_box_spacing_set(text, 1);
				const char *name = net->ssid[0] ? net->ssid : "Hidden";
				char *ssid_copy = dock_duplicate(wifi_key(net));
				atom_widget *name_btn = dock_button_add(text, name, wifi_connect, ssid_copy);
				if (name_btn) {
					atom_style(name_btn, net->connected ? "accent" : "flat");
					atom_on(name_btn, ATOM_DESTROY, free_ssid, ssid_copy);
				} else {
					free(ssid_copy);
				}
				const char *sub = NULL;
				DOCK_OWNED(char) *sub_owned = NULL;
				if (network.open_panel->action_key[0] &&
				    !strcmp(network.open_panel->action_key, wifi_key(net))) {
					if (!strcmp(network.open_panel->action_kind, "connect"))
						sub = "Connecting…";
					else if (!strcmp(network.open_panel->action_kind, "disconnect"))
						sub = "Disconnecting…";
					else if (!strcmp(network.open_panel->action_kind, "forget"))
						sub = "Forgetting…";
				} else if (network.open_panel->failure_key[0] &&
					   !strcmp(network.open_panel->failure_key, wifi_key(net))) {
					sub = network.open_panel->failure_reason;
				} else if (net->connected) {
					sub = "Connected";
				}
				if (sub) {
					atom_widget *sl = atom_label_add(text, sub);
					atom_style(sl, "muted");
				}
				if (network_requires_credentials(net->security)) {
					atom_widget *lock = atom_label_add(row, "\xf3\xb0\x8c\xbe");
					atom_style(lock, "muted");
				}
				if (network_can_forget_network(net)) {
					char *forget_ssid = dock_duplicate(wifi_key(net));
					atom_widget *fg = dock_button_add(row, "\xf3\xb0\x85\x99",
						wifi_forget, forget_ssid);
					if (fg) {
						atom_tooltip_set(fg, "Forget network");
						atom_on(fg, ATOM_DESTROY, free_ssid, forget_ssid);
					} else {
						free(forget_ssid);
					}
				}
				if (network.open_panel->password_key[0] &&
				    !strcmp(network.open_panel->password_key, wifi_key(net))) {
					atom_widget *prompt = atom_box_add(col, ATOM_VERTICAL);
					atom_box_padding_set(prompt, 4);
					atom_box_spacing_set(prompt, 4);
					network.open_panel->pass_entry = atom_entry_add(prompt);
					if (network.open_panel->pass_entry)
						atom_entry_placeholder_set(network.open_panel->pass_entry,
							"Passphrase");
					atom_widget *prow = atom_box_add(prompt, ATOM_HORIZONTAL);
					atom_box_spacing_set(prow, 6);
					dock_button_add(prow, "\xf3\xb0\x84\xac", confirm_password, NULL);
					dock_button_add(prow, "Cancel", cancel_password, NULL);
				}
			}
		}
	}

	atom_separator_add(col);
	atom_widget *ver = atom_label_add(col, "tamlinux.network v" NETWORK_VERSION);
	atom_style(ver, "muted");
}
