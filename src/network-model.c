/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "network-private.h"

static const char *const wifi_glyphs[] = {
	"\xf3\xb0\xa4\xaf", /* 󰤯 */
	"\xf3\xb0\xa4\x9f", /* 󰤟 */
	"\xf3\xb0\xa4\xa2", /* 󰤢 */
	"\xf3\xb0\xa4\xa5", /* 󰤥 */
	"\xf3\xb0\xa4\xa8", /* 󰤨 */
};

/* ---------- time ---------- */

static int64_t now_ms(void)
{
	return dock_wall_us() / 1000;
}

/* ---------- pure helpers (unit-tested) ---------- */

char *network_decode_iw_ssid(const char *raw)
{
	if (!raw)
		return dock_duplicate("");
	dock_text *out = dock_text_new(NULL);
	for (const char *p = raw; *p; ) {
		if (p[0] == '\\' && p[1] == 'x' && ascii_hex(p[2]) &&
		    ascii_hex(p[3])) {
			char hex[3] = { p[2], p[3], 0 };
			int byte = (int)strtol(hex, NULL, 16);
			if (byte < 32 || byte == 127)
				dock_text_char(out, '?');
			else
				dock_text_char(out, (char)byte);
			p += 4;
		} else {
			dock_text_char(out, *p++);
		}
	}
	return dock_text_take(out);
}

void network_parse_status(const char *raw, struct status_info *out)
{
	memset(out, 0, sizeof(*out));
	dock_copy(out->kind, "disconnected", sizeof(out->kind));
	out->strength = -1;
	DOCK_OWNED(char) *line = dock_duplicate(raw ? raw : "disconnected\t\t\t");
	dock_chomp(line);
	/* dock_split drops empty trailing tokens and NUL-terminates the
	 * vector, so only walk slots that exist. */
	DOCK_OWNED(string_list) parts = dock_split(line, "\t", 4);
	const char *kind = parts[0];
	const char *label = kind ? parts[1] : NULL;
	const char *strength = label ? parts[2] : NULL;
	const char *freq = strength ? parts[3] : NULL;
	if (kind && *kind)
		dock_copy(out->kind, kind, sizeof(out->kind));
	if (label)
		dock_copy(out->label, label, sizeof(out->label));
	if (strength && *strength)
		out->strength = (int)strtol(strength, NULL, 10);
	else
		out->strength = -1;
	if (freq && *freq)
		dock_copy(out->frequency, freq, sizeof(out->frequency));
}

int network_wifi_icon_index(int strength)
{
	int index = (int)ceil(strength / 20.0) - 1;
	if (index < 0)
		index = 0;
	if (index > 4)
		index = 4;
	return index;
}

const char *network_wifi_icon_for(int strength)
{
	return wifi_glyphs[network_wifi_icon_index(strength)];
}

const char *network_connection_icon(const char *kind, int signal)
{
	if (kind && !strcmp(kind, "wifi"))
		return network_wifi_icon_for(signal < 0 ? 0 : signal);
	if (kind && !strcmp(kind, "ethernet"))
		return NETWORK_GLYPH_ETHERNET;
	return NETWORK_GLYPH_DISCONNECTED;
}

char *network_format_header_speed(const char *mbps)
{
	int v = mbps && *mbps ? (int)strtol(mbps, NULL, 10) : 0;
	if (v <= 0)
		return dock_duplicate("");
	if (v >= 1000) {
		if (v % 1000 == 0)
			return dock_format("%dgbit", v / 1000);
		return dock_format("%.1fgbit", v / 1000.0);
	}
	return dock_format("%dmbit", v);
}

static char *format_header_freq(const char *mhz)
{
	double v = mhz && *mhz ? strtod(mhz, NULL) : 0;
	if (!v)
		return dock_duplicate("");
	if (v >= 2400 && v < 2500)
		return dock_duplicate("2.4ghz");
	if (v >= 4900 && v < 5925)
		return dock_duplicate("5ghz");
	if (v >= 5925 && v < 7125)
		return dock_duplicate("6ghz");
	if (v >= 57000 && v < 71000)
		return dock_duplicate("60ghz");
	double ghz = v / 1000.0;
	if (fmod(ghz, 1.0) == 0)
		return dock_format("%.0fghz", ghz);
	return dock_format("%.1fghz", ghz);
}

char *network_band_label(const char *band_id)
{
	if (!band_id || !*band_id)
		return dock_duplicate("");
	if (!strcmp(band_id, "auto"))
		return dock_duplicate("Auto");
	return dock_format("%sghz", band_id);
}

char *network_band_section_title(const char *selected, const char *current)
{
	if (selected && strcmp(selected, "auto") != 0)
		return dock_duplicate("WI-FI BAND");
	DOCK_OWNED(char) *label = network_band_label(current);
	if (!label || !*label)
		return dock_duplicate("WI-FI BAND");
	DOCK_OWNED(char) *upper = dock_case_copy(label, -1, true);
	return dock_format("WI-FI BAND: %s", upper);
}

char *network_band_tooltip(const char *band_id)
{
	if (!band_id || !*band_id)
		return dock_duplicate("");
	if (!strcmp(band_id, "auto"))
		return dock_duplicate("Let Wi-Fi pick the band");
	DOCK_OWNED(char) *label = network_band_label(band_id);
	return dock_format("Stay on %s", label);
}

static void parse_key_value(const char *raw, dock_table *out)
{
	DOCK_OWNED(string_list) lines = dock_split(raw ? raw : "", "\n", -1);
	for (size_t i = 0; lines[i]; i++) {
		const char *line = lines[i];
		if (!*line)
			continue;
		const char *tab = strchr(line, '\t');
		if (!tab)
			continue;
		DOCK_OWNED(char) *key = strndup(line, (size_t)(tab - line));
		const char *val = tab + 1;
		if (!strcmp(key, "ssid")) {
			DOCK_OWNED(char) *decoded = network_decode_iw_ssid(val);
			dock_table_put(out, key, dock_take_string(&decoded));
		} else {
			DOCK_OWNED(char) *trimmed = dock_duplicate(val);
			dock_strip(trimmed);
			dock_table_put(out, key, dock_take_string(&trimmed));
		}
	}
}

void network_parse_band_status(const char *raw, struct band_info *out)
{
	memset(out, 0, sizeof(*out));
	dock_copy(out->selected, "auto", sizeof(out->selected));
	DOCK_OWNED(dock_table) *kv = dock_table_new(true);
	parse_key_value(raw, kv);
	const char *b = dock_table_get(kv, "band");
	const char *sel = dock_table_get(kv, "selected");
	const char *avail = dock_table_get(kv, "available");
	if (b)
		dock_copy(out->band, b, sizeof(out->band));
	if (sel && *sel)
		dock_copy(out->selected, sel, sizeof(out->selected));
	if (avail && *avail) {
		DOCK_OWNED(string_list) toks = dock_split(avail, " ", -1);
		for (size_t i = 0; toks[i] && out->available_count < TAM_ARRAY_LEN(out->available); i++) {
			if (!*toks[i])
				continue;
			dock_copy(out->available[out->available_count], toks[i],
				sizeof(out->available[0]));
			out->available_count++;
		}
	}
}

void network_parse_details(const char *raw, struct details_info *out)
{
	memset(out, 0, sizeof(*out));
	if (!raw || !*raw)
		return;
	DOCK_OWNED(dock_table) *kv = dock_table_new(true);
	parse_key_value(raw, kv);
	const char *iface = dock_table_get(kv, "iface");
	if (!iface || !*iface)
		return;
	out->present = true;
	dock_copy(out->iface, iface, sizeof(out->iface));
	const char *type = dock_table_get(kv, "type");
	if (type)
		dock_copy(out->type, type, sizeof(out->type));
	const char *ip = dock_table_get(kv, "ip");
	if (ip)
		dock_copy(out->ip, ip, sizeof(out->ip));
	const char *gw = dock_table_get(kv, "gateway");
	if (gw)
		dock_copy(out->gateway, gw, sizeof(out->gateway));
	const char *ssid = dock_table_get(kv, "ssid");
	if (ssid)
		dock_copy(out->ssid, ssid, sizeof(out->ssid));
	const char *speed = dock_table_get(kv, "speed");
	if (speed)
		dock_copy(out->speed, speed, sizeof(out->speed));
	const char *duplex = dock_table_get(kv, "duplex");
	if (duplex)
		dock_copy(out->duplex, duplex, sizeof(out->duplex));
	if (dock_table_has(kv, "rx_bytes")) {
		out->has_rx = true;
		out->rx_bytes = strtod(dock_table_get(kv, "rx_bytes"), NULL);
		const char *tx = dock_table_get(kv, "tx_bytes");
		out->tx_bytes = strtod(tx ? tx : "0", NULL);
	}
	if (dock_table_has(kv, "router_ping_ms")) {
		out->has_router_key = true;
		const char *v = dock_table_get(kv, "router_ping_ms");
		dock_copy(out->router_ping_raw, v ? v : "", sizeof(out->router_ping_raw));
	}
	if (dock_table_has(kv, "internet_ping_ms")) {
		out->has_internet_key = true;
		const char *v = dock_table_get(kv, "internet_ping_ms");
		dock_copy(out->internet_ping_raw, v ? v : "", sizeof(out->internet_ping_raw));
	}
}

char *network_format_bytes(double bytes)
{
	double n = (!isfinite(bytes) || bytes < 0) ? 0 : bytes;
	if (n < 1024)
		return dock_format("%d B", (int)llround(n));
	if (n < 1024 * 1024)
		return dock_format("%.1f KB", n / 1024.0);
	if (n < 1024.0 * 1024 * 1024)
		return dock_format("%.1f MB", n / (1024.0 * 1024));
	return dock_format("%.2f GB", n / (1024.0 * 1024 * 1024));
}

char *network_format_rate(double bytes_per_sec)
{
	DOCK_OWNED(char) *b = network_format_bytes(bytes_per_sec);
	return dock_format("%s/s", b);
}

char *network_format_packet_loss(int percent, bool has_samples)
{
	if (!has_samples)
		return dock_duplicate("--");
	if (percent <= 0)
		return dock_duplicate("0%");
	return dock_format("%d%%", percent);
}

char *network_format_ping_latency(double ms, bool has_samples)
{
	if (!has_samples)
		return dock_duplicate("--");
	if (!isfinite(ms) || ms < 0)
		return dock_duplicate("Timeout");
	if (ms > 0 && ms < 10)
		return dock_format("%.1f ms", ms);
	return dock_format("%.0f ms", ms);
}

bool network_requires_credentials(const char *security)
{
	if (!security || !*security)
		return true;
	if (!dock_ascii_compare(security, "open") || !dock_ascii_compare(security, "--") ||
	    !dock_ascii_compare(security, "owe") || dock_has_prefix(security, "OWE"))
		return false;
	return true;
}

bool network_can_forget_network(const struct wifi_net *net)
{
	return net && net->known && !net->connected;
}

int network_cmp_wifi(const void * a, const void * b)
{
	const struct wifi_net *x = *(struct wifi_net *const *)a;
	const struct wifi_net *y = *(struct wifi_net *const *)b;
	if (x->connected != y->connected)
		return x->connected ? -1 : 1;
	if (x->known != y->known)
		return x->known ? -1 : 1;
	return y->strength - x->strength;
}

const char *network_wifi_section_title(dock_list *nets, size_t index)
{
	if (!nets || index >= nets->len)
		return "";
	struct wifi_net *net = (nets)->data[index];
	if (net->known && index == 0)
		return "KNOWN NETWORKS";
	if (!net->known && (index == 0 ||
	    ((struct wifi_net *)(nets)->data[index - 1])->known))
		return "OTHER NETWORKS";
	return "";
}

void network_apply_throughput(const struct details_info *sample)
{
	int64_t now = now_ms();
	const char *iface = sample && sample->present ? sample->iface : "";
	double rx = sample && sample->has_rx ? sample->rx_bytes : 0;
	double tx = sample && sample->has_rx ? sample->tx_bytes : 0;
	if (!sample || !sample->has_rx) {
		network.has_transfer_stats = false;
		network.download_rate = network.upload_rate = 0;
		return;
	}
	network.has_transfer_stats = true;
	if (strcmp(iface, network.prev_iface) != 0 || network.prev_sample_ms == 0) {
		dock_copy(network.prev_iface, iface, sizeof(network.prev_iface));
		network.prev_rx = rx;
		network.prev_tx = tx;
		network.prev_sample_ms = now;
		network.download_rate = network.upload_rate = 0;
		return;
	}
	int64_t dt = now - network.prev_sample_ms;
	if (dt > 0) {
		network.download_rate = fmax(0.0, (rx - network.prev_rx) * 1000.0 / (double)dt);
		network.upload_rate = fmax(0.0, (tx - network.prev_tx) * 1000.0 / (double)dt);
	}
	dock_copy(network.prev_iface, iface, sizeof(network.prev_iface));
	network.prev_rx = rx;
	network.prev_tx = tx;
	network.prev_sample_ms = now;
}

static double ping_sample_value(const char *raw, bool *ok)
{
	*ok = false;
	if (!raw || !*raw)
		return NAN;
	char *end = NULL;
	errno = 0;
	double v = strtod(raw, &end);
	if (errno || end == raw || !isfinite(v) || v < 0)
		return NAN;
	*ok = true;
	return v;
}

static void append_ping(double *buf, size_t *count, double value)
{
	if (*count < PING_HISTORY) {
		buf[(*count)++] = value;
		return;
	}
	memmove(buf, buf + 1, (PING_HISTORY - 1) * sizeof(double));
	buf[PING_HISTORY - 1] = value;
}

static double average_ping(const double *buf, size_t count, size_t limit)
{
	if (!count)
		return -1;
	size_t start = count > limit ? count - limit : 0;
	double total = 0;
	size_t n = 0;
	for (size_t i = start; i < count; i++) {
		if (!isfinite(buf[i]) || buf[i] < 0)
			continue;
		total += buf[i];
		n++;
	}
	return n ? total / (double)n : -1;
}

static int ping_loss_percent(const double *buf, size_t count)
{
	if (!count)
		return 0;
	size_t lost = 0;
	for (size_t i = 0; i < count; i++)
		if (!isfinite(buf[i]))
			lost++;
	return (int)llround((lost * 100.0) / (double)count);
}

void network_apply_ping(const struct details_info *sample)
{
	const char *iface = sample && sample->present ? sample->iface : "";
	if (!*iface || strcmp(iface, network.ping_iface) != 0) {
		dock_copy(network.ping_iface, iface, sizeof(network.ping_iface));
		network.router_count = network.internet_count = 0;
		network.router_latency = network.internet_latency = -1;
		network.packet_loss = 0;
		network.has_internet_ping = false;
	}
	if (!sample || !sample->present)
		return;
	if (sample->has_router_key) {
		bool ok = false;
		double v = ping_sample_value(sample->router_ping_raw, &ok);
		append_ping(network.router_samples, &network.router_count, ok ? v : NAN);
		network.router_latency = average_ping(network.router_samples, network.router_count, PING_AVERAGE);
	} else {
		network.router_count = 0;
		network.router_latency = -1;
	}
	if (sample->has_internet_key) {
		bool ok = false;
		double v = ping_sample_value(sample->internet_ping_raw, &ok);
		append_ping(network.internet_samples, &network.internet_count, ok ? v : NAN);
		network.internet_latency = average_ping(network.internet_samples, network.internet_count, PING_AVERAGE);
		network.packet_loss = ping_loss_percent(network.internet_samples, network.internet_count);
		network.has_internet_ping = network.internet_count > 0;
	} else {
		network.internet_count = 0;
		network.internet_latency = -1;
		network.packet_loss = 0;
		network.has_internet_ping = false;
	}
}

char *network_build_tooltip(void)
{
	if (!strcmp(network.status.kind, "disconnected") || !*network.status.kind) {
		return dock_format("Disconnected\n\ntamlinux.network v%s", NETWORK_VERSION);
	}
	dock_text *out = dock_text_new(NULL);
	if (!strcmp(network.status.kind, "ethernet")) {
		DOCK_OWNED(char) *spd = network_format_header_speed(network.details.speed);
		dock_text_printf(out, "Ethernet %s",
			network.details.iface[0] ? network.details.iface : network.status.label);
		if (spd && *spd)
			dock_text_printf(out, " · %s", spd);
	} else {
		const char *name = network.details.ssid[0] ? network.details.ssid :
			(network.status.label[0] ? network.status.label : "Wi-Fi");
		dock_text_append(out, name);
		if (network.status.strength >= 0)
			dock_text_printf(out, " · %d%%", network.status.strength);
		DOCK_OWNED(char) *freq = format_header_freq(network.status.frequency);
		if (freq && *freq)
			dock_text_printf(out, " · %s", freq);
	}
	dock_text_char(out, '\n');
	if (network.details.ip[0])
		dock_text_printf(out, "IP %s", network.details.ip);
	if (network.details.gateway[0])
		dock_text_printf(out, "%sgw %s", network.details.ip[0] ? " · " : "", network.details.gateway);
	if (network.details.ip[0] || network.details.gateway[0])
		dock_text_char(out, '\n');
	if (network.has_transfer_stats) {
		DOCK_OWNED(char) *down = network_format_rate(network.download_rate);
		DOCK_OWNED(char) *up = network_format_rate(network.upload_rate);
		dock_text_printf(out, "Down %s · Up %s\n", down, up);
	}
	if (network.has_internet_ping) {
		DOCK_OWNED(char) *ping = network_format_ping_latency(network.internet_latency, true);
		dock_text_printf(out, "Ping %s\n", ping);
	}
	dock_text_printf(out, "\ntamlinux.network v%s", NETWORK_VERSION);
	return dock_text_take(out);
}
