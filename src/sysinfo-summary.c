/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lightweight, zero-subprocess System information preview for the Settings
 * right pane. Reads /proc, /sys, statvfs("/") and libtam's tam_power directly
 * so hovering System information is instant, while keeping a deep-dive button
 * to open the full tam-lets sysinfo applet. */
#define _POSIX_C_SOURCE 200809L
#include "sysinfo-summary.h"

#include "dock-util.h"

#include <ctype.h>
#include <dirent.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <tam.h>
#include <tam_jtree.h>
#include <tam_power.h>
#include <unistd.h>

#define SYSINFO_GLYPH "\xf3\xb0\x8d\x9b"

static struct {
	atom_widget *root;
	atom_widget *power_host;
	atom_widget *power_box;
	tam_power_t *power;
} si;

static char *read_trim_file(const char *path)
{
	g_autofree char *raw = NULL;
	if (!path || !g_file_get_contents(path, &raw, NULL, NULL) || !raw)
		return NULL;
	g_strstrip(raw);
	return *raw ? g_steal_pointer(&raw) : NULL;
}

static void add_kv_row(atom_widget *parent, const char *key, const char *value)
{
	atom_widget *row = atom_box_add(parent, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	atom_widget *k = atom_label_add(row, key);
	if (k) {
		atom_style(k, "muted");
		atom_min_size(k, 108, 0);
	}
	atom_widget *v = atom_label_add(row, value && *value ? value : "--");
	if (v) {
		atom_style(v, "small");
		atom_expand(v, 1, 0);
	}
}

static char *read_cpu_model(void)
{
	g_autofree char *raw = NULL;
	if (!g_file_get_contents("/proc/cpuinfo", &raw, NULL, NULL) || !raw)
		return NULL;
	const char *p = strstr(raw, "model name");
	if (!p)
		return NULL;
	p = strchr(p, ':');
	if (!p)
		return NULL;
	p++;
	while (*p == ' ' || *p == '\t')
		p++;
	const char *end = strchr(p, '\n');
	g_autofree char *line = end ? g_strndup(p, (size_t)(end - p)) : g_strdup(p);
	/* Trim verbose suffixes like " w/ Radeon Graphics" or " CPU @ ..." */
	char *cut = strstr(line, " w/ ");
	if (cut)
		*cut = '\0';
	cut = strstr(line, " with ");
	if (cut)
		*cut = '\0';
	cut = strstr(line, " @ ");
	if (cut)
		*cut = '\0';
	g_strstrip(line);
	return *line ? g_steal_pointer(&line) : NULL;
}

static char *read_loadavg(void)
{
	g_autofree char *raw = read_trim_file("/proc/loadavg");
	if (!raw)
		return NULL;
	double l1 = 0, l5 = 0, l15 = 0;
	if (sscanf(raw, "%lf %lf %lf", &l1, &l5, &l15) == 3)
		return g_strdup_printf("%.2f, %.2f, %.2f", l1, l5, l15);
	return NULL;
}

static bool read_cpu_temp(double *out_c)
{
	DIR *dir = opendir("/sys/class/hwmon");
	if (!dir)
		return false;
	static const char *const preferred[] = { "k10temp", "coretemp", "zenpower", "acpitz", NULL };
	double best = -1.0;
	int best_rank = 99;
	struct dirent *de;
	while ((de = readdir(dir)) != NULL) {
		if (de->d_name[0] == '.')
			continue;
		g_autofree char *name_path = g_strdup_printf("/sys/class/hwmon/%s/name", de->d_name);
		g_autofree char *name = read_trim_file(name_path);
		if (!name)
			continue;
		int rank = 50;
		for (int i = 0; preferred[i]; i++) {
			if (strcmp(name, preferred[i]) == 0) {
				rank = i;
				break;
			}
		}
		if (rank >= best_rank)
			continue;
		g_autofree char *temp_path = g_strdup_printf("/sys/class/hwmon/%s/temp1_input", de->d_name);
		g_autofree char *val = read_trim_file(temp_path);
		if (!val)
			continue;
		long milli = strtol(val, NULL, 10);
		if (milli > 0 && milli < 150000) {
			best = (double)milli / 1000.0;
			best_rank = rank;
		}
	}
	closedir(dir);
	if (best < 0.0)
		return false;
	*out_c = best;
	return true;
}

static void read_memory_info(char **mem_out, char **swap_out)
{
	*mem_out = NULL;
	*swap_out = NULL;
	g_autofree char *raw = NULL;
	if (!g_file_get_contents("/proc/meminfo", &raw, NULL, NULL) || !raw)
		return;
	unsigned long long mem_total = 0, mem_avail = 0, swap_total = 0, swap_free = 0;
	g_auto(GStrv) lines = g_strsplit(raw, "\n", -1);
	for (size_t i = 0; lines[i]; i++) {
		unsigned long long kb = 0;
		if (sscanf(lines[i], "MemTotal: %llu kB", &kb) == 1)
			mem_total = kb;
		else if (sscanf(lines[i], "MemAvailable: %llu kB", &kb) == 1)
			mem_avail = kb;
		else if (sscanf(lines[i], "SwapTotal: %llu kB", &kb) == 1)
			swap_total = kb;
		else if (sscanf(lines[i], "SwapFree: %llu kB", &kb) == 1)
			swap_free = kb;
	}
	if (mem_total > 0) {
		unsigned long long used = mem_total > mem_avail ? mem_total - mem_avail : 0;
		double used_g = (double)used / (1024.0 * 1024.0);
		double tot_g = (double)mem_total / (1024.0 * 1024.0);
		int pct = (int)((used * 100ULL + mem_total / 2) / mem_total);
		*mem_out = g_strdup_printf("%.1f / %.1f GiB (%d%%)", used_g, tot_g, pct);
	}
	if (swap_total > 0) {
		unsigned long long used = swap_total > swap_free ? swap_total - swap_free : 0;
		double used_g = (double)used / (1024.0 * 1024.0);
		double tot_g = (double)swap_total / (1024.0 * 1024.0);
		int pct = (int)((used * 100ULL + swap_total / 2) / swap_total);
		*swap_out = g_strdup_printf("%.1f / %.1f GiB (%d%%)", used_g, tot_g, pct);
	}
}

static char *read_root_disk(void)
{
	struct statvfs st;
	if (statvfs("/", &st) != 0 || st.f_blocks == 0)
		return NULL;
	unsigned long long total = (unsigned long long)st.f_blocks * st.f_frsize;
	unsigned long long avail = (unsigned long long)st.f_bavail * st.f_frsize;
	unsigned long long used = total > avail ? total - avail : 0;
	double used_g = (double)used / (1024.0 * 1024.0 * 1024.0);
	double tot_g = (double)total / (1024.0 * 1024.0 * 1024.0);
	int pct = (int)((used * 100ULL + total / 2) / total);
	return g_strdup_printf("%.0f / %.0f GiB (%d%%)", used_g, tot_g, pct);
}

static char *read_uptime_text(void)
{
	g_autofree char *raw = read_trim_file("/proc/uptime");
	if (!raw)
		return NULL;
	double secs = 0;
	if (sscanf(raw, "%lf", &secs) != 1 || secs < 0)
		return NULL;
	unsigned long total_m = (unsigned long)(secs / 60.0);
	unsigned long days = total_m / (60 * 24);
	unsigned long hours = (total_m / 60) % 24;
	unsigned long mins = total_m % 60;
	if (days > 0)
		return g_strdup_printf("%lud %luh %lum", days, hours, mins);
	if (hours > 0)
		return g_strdup_printf("%luh %lum", hours, mins);
	return g_strdup_printf("%lum", mins);
}

static void power_profile_clicked(atom_widget *button, void *data)
{
	const char *profile = data;
	if (!si.power || !tam_power_set(si.power, profile))
		atom_tooltip_show(button, "Power profile is unavailable");
}

static const char *profile_label(const char *id)
{
	if (strcmp(id, "power-saver") == 0)
		return "Saver";
	if (strcmp(id, "balanced") == 0)
		return "Balanced";
	if (strcmp(id, "performance") == 0)
		return "Performance";
	return id;
}

static void render_power_profiles(void)
{
	if (!si.root || !si.power_host || !si.power)
		return;
	atom_del(si.power_box);
	si.power_box = NULL;
	const struct tam_power_profiles *p = tam_power_current(si.power);
	if (!p || p->count == 0)
		return;

	atom_widget *wrap = atom_box_add(si.power_host, ATOM_VERTICAL);
	if (!wrap)
		return;
	atom_box_padding_set(wrap, 0);
	atom_box_spacing_set(wrap, 4);
	si.power_box = wrap;

	atom_widget *hdr = atom_label_add(wrap, "POWER PROFILE");
	if (hdr)
		atom_style(hdr, "heading");
	atom_widget *row = atom_box_add(wrap, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 6);
	for (size_t i = 0; i < p->count; i++) {
		const char *id = p->names[i];
		bool active = p->active[0] && strcmp(p->active, id) == 0;
		g_autofree char *label = active
			? g_strdup_printf("\xe2\x9c\x93 %s", profile_label(id))
			: g_strdup(profile_label(id));
		atom_widget *btn = dock_button_add(row, label, power_profile_clicked, (void *)id);
		if (btn) {
			atom_expand(btn, 1, 0);
			if (active)
				atom_style(btn, "primary");
		}
	}
}

static void power_changed(void *data)
{
	(void)data;
	render_power_profiles();
}

static void open_btop(atom_widget *button, void *data)
{
	(void)data;
	g_autofree char *helper = dock_tam_helper("tam-launch-terminal");
	const char *argv[] = { helper ? helper : "tam-launch-terminal", "btop", NULL };
	if (tam_spawn_detached(argv) != 0)
		atom_tooltip_show(button, "Could not open btop");
}

static void summary_destroyed(atom_widget *w, void *data)
{
	(void)data;
	if (si.root != w)
		return;
	if (si.power) {
		tam_power_close(si.power);
		si.power = NULL;
	}
	memset(&si, 0, sizeof(si));
}

static bool fill_from_fixture(atom_widget *card)
{
	const char *offline = g_getenv("TAMLINUX_SYSINFO_OFFLINE");
	const char *path = g_getenv("TAMLINUX_SYSINFO_FIXTURE");
	if ((!offline || !*offline) || !path || *path != '/')
		return false;
	tam_jtree *doc = tam_jtree_read_file(path, 65536, TAM_JTREE_OBJECT, NULL);
	if (!doc)
		return false;
	tam_jtree *cpu = tam_jtree_object_get(doc, "cpu");
	tam_jtree *mem = tam_jtree_object_get(doc, "memory");
	const char *model = tam_jtree_str(cpu, "model", NULL);
	const char *load = tam_jtree_str(cpu, "load_avg", NULL);
	const char *topo = tam_jtree_str(cpu, "topology", NULL);
	if (model && *model) {
		g_autofree char *s = (topo && *topo)
			? g_strdup_printf("%s (%s)", model, topo)
			: g_strdup(model);
		add_kv_row(card, "Processor", s);
	}
	if (load && *load)
		add_kv_row(card, "Load average", load);
	tam_jtree *used = tam_jtree_object_get(mem, "used_gib");
	tam_jtree *tot = tam_jtree_object_get(mem, "total_gib");
	if (used && tot) {
		g_autofree char *s = g_strdup_printf("%.1f / %.1f GiB",
			tam_jtree_get_double(used), tam_jtree_get_double(tot));
		add_kv_row(card, "Memory", s);
	}
	tam_jtree_put(doc);
	return true;
}

bool sysinfo_summary_panel(atom_widget *col, atom_cb open_full_cb, void *cb_data)
{
	if (!col)
		return false;
	atom_widget *root = atom_box_add(col, ATOM_VERTICAL);
	if (!root || atom_on(root, ATOM_DESTROY, summary_destroyed, NULL) != 0) {
		atom_del(root);
		return false;
	}
	atom_box_padding_set(root, 0);
	atom_box_spacing_set(root, 8);
	atom_expand(root, 1, 0);

	if (si.power) {
		tam_power_close(si.power);
		si.power = NULL;
	}
	memset(&si, 0, sizeof(si));
	si.root = root;

	atom_style(atom_label_add(root, SYSINFO_GLYPH "  System information"), "title");

	g_autofree char *product = read_trim_file("/sys/class/dmi/id/product_name");
	const char *host = dock_hostname();
	if (product && *product)
		atom_style(atom_label_add(root, product), "small");
	else if (*host)
		atom_style(atom_label_add(root, host), "small");

	atom_widget *card = atom_box_add(root, ATOM_VERTICAL);
	if (card) {
		atom_style(card, "card");
		atom_box_padding_set(card, 8);
		atom_box_spacing_set(card, 4);

		if (!fill_from_fixture(card)) {
			g_autofree char *model = read_cpu_model();
			long cpus = sysconf(_SC_NPROCESSORS_ONLN);
			if (model && cpus > 0) {
				g_autofree char *cpu_s = g_strdup_printf("%s (%ld threads)", model, cpus);
				add_kv_row(card, "Processor", cpu_s);
			} else if (model) {
				add_kv_row(card, "Processor", model);
			}

			g_autofree char *load = read_loadavg();
			if (load)
				add_kv_row(card, "Load average", load);

			double temp_c = 0.0;
			if (read_cpu_temp(&temp_c)) {
				g_autofree char *t = g_strdup_printf("%.1f\xc2\xb0""C", temp_c);
				add_kv_row(card, "CPU temp", t);
			}

			g_autofree char *mem = NULL, *swap = NULL;
			read_memory_info(&mem, &swap);
			if (mem)
				add_kv_row(card, "Memory", mem);
			if (swap)
				add_kv_row(card, "Swap", swap);

			g_autofree char *disk = read_root_disk();
			if (disk)
				add_kv_row(card, "Storage (/)", disk);

			g_autofree char *up = read_uptime_text();
			if (up)
				add_kv_row(card, "Uptime", up);
		}
	}

	si.power_host = atom_box_add(root, ATOM_VERTICAL);
	if (si.power_host) {
		atom_box_padding_set(si.power_host, 0);
		atom_box_spacing_set(si.power_host, 0);
	}
	const char *offline = g_getenv("TAMLINUX_SYSINFO_OFFLINE");
	if ((!offline || !*offline) && atom_main_loop()) {
		si.power = tam_power_open(atom_main_loop(), power_changed, NULL);
		if (si.power)
			render_power_profiles();
	}

	atom_widget *actions = atom_box_add(root, ATOM_HORIZONTAL);
	if (actions) {
		atom_box_padding_set(actions, 0);
		atom_box_spacing_set(actions, 6);
		if (open_full_cb) {
			atom_widget *full = dock_button_add(actions,
				"Open full System information", open_full_cb, cb_data);
			if (full)
				atom_expand(full, 1, 0);
		}
		dock_button_add(actions, "Open btop", open_btop, NULL);
	}
	return true;
}
