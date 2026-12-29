/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dock-private.h"
#include "clock-widget.h"
#include "keyboard-widget.h"
#include "keyboard-board.h"
#include "network-widget.h"
#include "bluetooth-widget.h"
#include "audio-widget.h"
#include "display-widget.h"
#include "components-panel.h"
#include "power-widget.h"
#include "tray-widget.h"
#include "notify-panel.h"
#include "notify-server.h"
#include "notify-toast.h"
#include "version-widget.h"
#include <math.h>

/* What shows before fred.agents (or at the start of the right group) only
 * while something needs attention, unless the bar has the item itself. */
static const struct {
	const char *id;
	enum panel_kind kind;
} attention[ATTENTION_COUNT] = {
	{ NOTIFY_ID, PANEL_NOTIFY },
	{ POWER_ID, PANEL_POWER },
	{ AUDIO_ID, PANEL_AUDIO },
	{ NETWORK_ID, PANEL_NETWORK },
};

#ifdef DOCK_DESIGNS
static void design_status_changed(void);
#endif

static const char *entry_id(tam_jtree *entry)
{
	return tam_jtree_is_type(entry, TAM_JTREE_STRING) ?
		tam_jtree_get_string(entry) : string(entry, "id");
}

GDesktopAppInfo *pin_info(const char *id)
{
	if (strncmp(id, "app:", 4) != 0 || !g_str_has_suffix(id, ".desktop") ||
	    strchr(id, '/') || id[4] == '-')
		return NULL;
	return g_desktop_app_info_new(id + 4);
}

/* The gear, the last item of the bar. */
static atom_widget *add_system(struct dock *dock, atom_widget *row);

static const char *item_style(bool selected, bool alert);

static bool applet_uses_canvas(enum applet applet)
{
	return applet == APPLET_AGENTS || applet == APPLET_TIDES;
}

static void tide_icon_metrics(atom_widget *canvas, struct atom_font *font,
	const char *words, int *wave_w, int *gap, int *words_w, float *dot_r)
{
	*dot_r = fmaxf(2.0f, (float)atom_widget_px(canvas, 240) / 100.0f);
	*wave_w = MAX(10, (int)lroundf((float)font->ascent * 1.65f));
	*words_w = *words ? atom_text_width(font, words, strlen(words)) : 0;
	*gap = *words ? MAX(3, atom_text_width(font, " ", 1) +
		atom_widget_px(canvas, 2)) : 0;
}

static void tide_icon_draw(struct atom_surface *s, atom_widget *canvas,
	struct atom_font *font, int x0, int text_y, int wave_w, float dot_r,
	int phase, atom_color fg)
{
	const float tau = 6.28318530717958647692f;
	const float mid_y = (float)text_y - (float)font->ascent * 0.42f;
	const float amp = fmaxf(3.0f, (float)font->ascent * 0.34f);
	const float span = fmaxf(1.0f, (float)wave_w - 2.0f * dot_r);
	const float stroke = fmaxf(1.25f, (float)atom_widget_px(canvas, 140) / 100.0f);
	enum { SAMPLES = 17 };
	float xy[2 * SAMPLES];
	for (int k = 0; k < SAMPLES; k++) {
		const float t = (float)k / (float)(SAMPLES - 1);
		xy[2 * k] = (float)x0 + dot_r + t * span;
		xy[2 * k + 1] = mid_y + cosf(tau * t) * amp;
	}
	const unsigned alpha = fg >> 24 ? fg >> 24 : 255u;
	const atom_color curve = (fg & 0xffffffu) | (((alpha * 128u) / 255u) << 24);
	atom_draw_polyline(s, xy, SAMPLES, stroke, curve);
	const float pt = (float)phase / 1000.0f;
	const float dx = (float)x0 + dot_r + pt * span;
	const float dy = mid_y + cosf(tau * pt) * amp;
	atom_draw_disc(s, dx, dy, dot_r, fg);
}

static void applet_icon_sync(atom_widget *canvas, enum applet applet)
{
	const struct atom_theme *t = atom_theme_get();
	const char *label = applet_label(applet);
	const int font_pt = atom_theme_metric(t, "button", "flat", NULL, "font");
	const int pad_x = atom_theme_metric(t, "button", "flat", NULL, "pad-x");
	const int pad_y = atom_theme_metric(t, "button", "flat", NULL, "pad-y");
	const int border = atom_theme_core_metric(t, "border");
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, font_pt);
	const int scale = MAX(1, atom_widget_px(canvas, 1200));
	int tw_log = font_pt;
	int th_log = font_pt;
	if (font && applet == APPLET_TIDES && applet_phase(applet) >= 0) {
		const char *words = applet_words(applet);
		int wave_w, gap, words_w;
		float dot_r;
		tide_icon_metrics(canvas, font, words, &wave_w, &gap, &words_w, &dot_r);
		tw_log = (int)(((long)(wave_w + gap + words_w) * 1200 + scale - 1) / scale);
		th_log = (int)(((long)font->line_h * 1200 + scale - 1) / scale);
	} else if (font && *label) {
		const int tw = atom_text_width(font, label, strlen(label));
		tw_log = (int)(((long)tw * 1200 + scale - 1) / scale);
		th_log = (int)(((long)font->line_h * 1200 + scale - 1) / scale);
	}
	atom_min_size(canvas, tw_log + 2 * pad_x + 2 * border,
		th_log + 2 * pad_y + 2 * border);
	atom_canvas_redraw(canvas);
}

static void applet_icon_draw(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	const size_t packed = GPOINTER_TO_SIZE(data);
	const struct dock *dock = &docks[packed / APPLET_COUNT];
	const enum applet applet = (enum applet)(packed % APPLET_COUNT);
	const bool selected = dock->selected == (int)(PANEL_APPLET + applet);
	const bool alert = applet_alert(applet);
	const char *style = item_style(selected, alert);
	const struct atom_theme *t = atom_theme_get();
	/* A canvas draws its own background, also the red one of an alert. */
	if (selected || alert) {
		const int radius = atom_widget_px(canvas,
			atom_theme_metric(t, "button", style, NULL, "radius"));
		const int border = MAX(1, atom_widget_px(canvas,
			atom_theme_core_metric(t, "border")));
		atom_draw_rrect(s, area, radius,
			atom_theme_color(t, "button", style, NULL, "bg"));
		atom_draw_rrect_border(s, area, radius, border,
			atom_theme_color(t, "button", style, NULL, "border"));
	}
	const int font_pt = atom_theme_metric(t, "button", style, NULL, "font");
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, font_pt);
	if (!font)
		return;
	const int border = atom_widget_px(canvas,
		atom_theme_core_metric(t, "border"));
	const int pad = atom_widget_px(canvas,
		atom_theme_metric(t, "button", style, NULL, "pad-x")) + border;
	const int avail = area.w - 2 * pad;
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	atom_color fg = 0;
	const char *color = applet_color(applet);
	if (!*color || !atom_color_parse(color, &fg))
		fg = atom_theme_color(t, "button", style, NULL, "fg");
	const int phase = applet == APPLET_TIDES ? applet_phase(applet) : -1;
	if (phase >= 0) {
		const char *words = applet_words(applet);
		int wave_w, gap, words_w;
		float dot_r;
		tide_icon_metrics(canvas, font, words, &wave_w, &gap, &words_w, &dot_r);
		const int tw = wave_w + gap + words_w;
		const int x = area.x + pad + (tw < avail ? (avail - tw) / 2 : 0);
		tide_icon_draw(s, canvas, font, x, y, wave_w, dot_r, phase, fg);
		if (*words)
			atom_text_draw_fit(s, font, x + wave_w + gap, y, words,
				strlen(words), MAX(1, avail - wave_w - gap), fg);
		return;
	}
	const char *label = applet_label(applet);
	if (!*label)
		return;
	const size_t len = strlen(label);
	const int tw = atom_text_width(font, label, len);
	const int x = area.x + pad + (tw < avail ? (avail - tw) / 2 : 0);
	atom_text_draw_fit(s, font, x, y, label, len, MAX(1, avail), fg);
}

static atom_widget *applet_icon_add(struct dock *dock, atom_widget *row,
	enum applet applet)
{
	const size_t packed = (size_t)(dock - docks) * APPLET_COUNT + (size_t)applet;
	atom_widget *canvas = atom_canvas_add(row, applet_icon_draw,
		GSIZE_TO_POINTER(packed));
	if (canvas)
		applet_icon_sync(canvas, applet);
	return canvas;
}

atom_widget *add_control(struct dock *dock, atom_widget *row, const char *id)
{
	if (!strcmp(id, SYSTEM_ID))
		return dock->system ? NULL : add_system(dock, row);
	if (!strcmp(id, KEYBOARD_LAYOUT_ID))
		return keyboard_layout_add(row, false);
	if (!strcmp(id, KEYBOARD_EXPLORER_ID))
		return keyboard_explorer_add(dock, row);
	if (!strcmp(id, "fred.tamversion")) {
		atom_widget *version = version_widget_add(row, show_bar_notes,
			NULL, false);
		return version ? register_panel(dock, version, PANEL_VERSION) : NULL;
	}
	if (strcmp(id, "fred.clock") == 0) {
		atom_widget *clock = atom_button_add(row, clock_label());
		if (clock) {
			atom_style(clock, "flat");
			return register_panel(dock, clock, PANEL_CLOCK);
		}
		return clock;
	}
	int applet = applet_find(id);
	if (applet >= 0) {
		if (applet_uses_canvas(applet)) {
			atom_widget *item = applet_icon_add(dock, row, applet);
			if (item) {
				atom_visible_set(item, applet_visible(applet));
				return register_panel(dock, item, PANEL_APPLET + applet);
			}
			return item;
		}
		atom_widget *item = atom_button_add(row, applet_label(applet));
		if (item) {
			atom_style(item, applet_alert(applet) ? "danger" : "flat");
			atom_visible_set(item, applet_visible(applet));
			return register_panel(dock, item, PANEL_APPLET + applet);
		}
		return item;
	}
	if (!strcmp(id, NETWORK_ID)) {
		atom_widget *network = atom_button_add(row, network_label());
		if (network) {
			atom_style(network, "flat");
			return register_panel(dock, network, PANEL_NETWORK);
		}
		return network;
	}
	if (!strcmp(id, BLUETOOTH_ID)) {
		atom_widget *bluetooth = atom_button_add(row, bluetooth_label());
		if (bluetooth) {
			atom_style(bluetooth, "flat");
			atom_visible_set(bluetooth, bluetooth_visible());
			return register_panel(dock, bluetooth, PANEL_BLUETOOTH);
		}
		return bluetooth;
	}
	if (!strcmp(id, AUDIO_ID)) {
		atom_widget *audio = atom_button_add(row, audio_label());
		if (audio) {
			atom_style(audio, "flat");
			return register_panel(dock, audio, PANEL_AUDIO);
		}
		return audio;
	}
	if (!strcmp(id, DISPLAY_ID)) {
		atom_widget *display = atom_button_add(row, display_label());
		if (display) {
			atom_style(display, "flat");
			return register_panel(dock, display, PANEL_DISPLAY);
		}
		return display;
	}
	if (!strcmp(id, NOTIFY_ID)) {
		atom_widget *notify = atom_button_add(row, notify_label());
		if (notify) {
			atom_style(notify, "flat");
			return register_panel(dock, notify, PANEL_NOTIFY);
		}
		return notify;
	}
	if (!strcmp(id, POWER_ID)) {
		atom_widget *power = atom_button_add(row, power_label());
		if (power) {
			atom_style(power, "flat");
			atom_visible_set(power, power_visible());
			return register_panel(dock, power, PANEL_POWER);
		}
		return power;
	}
	if (!strcmp(id, TRAY_ID)) {
		struct tray_actions actions = {
			.dock = dock,
			.popup = tray_open_popup,
			.show_panel = tray_ui_show,
			.show_menu = tray_ui_menu,
		};
		atom_widget *tray = tray_bar_add(row, &actions);
		if (tray) {
			atom_visible_set(tray, tray_visible());
			return register_panel(dock, tray, PANEL_TRAY);
		}
		return tray;
	}
	if (bar_widgets_supported(id)) {
		atom_widget *group = bar_widgets_add(row, id, dock->output.name,
			&dock->frozen, show_recording, dock);
		if (group)
			atom_data_set(group, dock);
		return group;
	}
	GDesktopAppInfo *app = pin_info(id);
	if (!app)
		return NULL;
	atom_widget *pin = add_app(row, id + 4, g_app_info_get_display_name(G_APP_INFO(app)));
	g_object_unref(app);
	return pin;
}

static void add_attention(struct dock *dock, atom_widget *row)
{
	if (dock->attention_added)
		return;
	dock->attention_added = true;
	for (size_t i = 0; i < ATTENTION_COUNT; i++) {
		dock->attention[i] = add_control(dock, row, attention[i].id);
		if (dock->attention[i])
			atom_visible_set(dock->attention[i], false);
	}
}

static atom_widget *add_system(struct dock *dock, atom_widget *row)
{
	atom_widget *gear = atom_button_add(row, "\xef\x80\x93");
	if (!gear)
		return NULL;
	atom_style(gear, "flat");
	atom_tooltip_set(gear, "Settings and controls");
	dock->system = register_panel(dock, gear, PANEL_SYSTEM);
	return dock->system;
}

const char *const bar_groups[3] = { "left", "center", "right" };

static bool group_has(size_t group, const char *wanted)
{
	tam_jtree *sections = member(layout, "layout");
	tam_jtree *entries = member(sections, bar_groups[group]);
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return false;
	size_t n = tam_jtree_array_length(entries);
	for (size_t i = 0; i < n && i < GROUP_LIMIT; i++)
		if (!strcmp(entry_id(tam_jtree_array_get_idx(entries, i)), wanted))
			return true;
	return false;
}

static atom_widget *add_group(struct dock *dock, atom_widget *row, size_t group)
{
	tam_jtree *sections = member(layout, "layout");
	tam_jtree *entries = member(sections, bar_groups[group]);
	if (!sections && group == 1) {
		atom_widget *clock = add_control(dock, row, "fred.clock");
		if (clock) {
			dock->anchor_index = dock->control_count;
			dock->controls[dock->control_count] = "fred.clock";
			dock->control_widgets[dock->control_count] = clock;
			dock->control_displaced[dock->control_count] = false;
			dock->control_count++;
		}
		return clock;
	}
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return NULL;
	atom_widget *configured = NULL, *clock = NULL;
	size_t configured_index = SIZE_MAX, clock_index = SIZE_MAX;
	const char *wanted = string(layout, "centerAnchor");
	size_t n = tam_jtree_array_length(entries);
	for (size_t i = 0; i < n && i < GROUP_LIMIT; i++) {
		const char *id = entry_id(tam_jtree_array_get_idx(entries, i));
		if (group == 2 && !strcmp(id, "fred.agents"))
			add_attention(dock, row);
		atom_widget *control = add_control(dock, row, id);
		if (!control)
			continue;
		size_t index = dock->control_count;
		dock->controls[index] = id;
		dock->control_widgets[index] = control;
		dock->control_displaced[index] = false;
		dock->control_count++;
		if (!configured && strcmp(id, wanted) == 0 && strcmp(id, "tamlinux.indicators") != 0) {
			configured = control;
			configured_index = index;
		}
		if (!clock && strcmp(id, "fred.clock") == 0) {
			clock = control;
			clock_index = index;
		}
	}
	if (group == 1) {
		dock->clock_anchor = clock;
		dock->anchor_index = configured ? configured_index : clock_index;
	}
	return configured ? configured : clock;
}

tam_jtree *clock_entry(void)
{
	return member(member(settings, "entries"), "fred.clock");
}

static bool clock_enabled(void)
{
	if (hidden)
		return false;
	tam_jtree *sections = member(layout, "layout");
	if (!sections)
		return true;
	for (size_t i = 0; i < G_N_ELEMENTS(bar_groups); i++) {
		tam_jtree *entries = member(sections, bar_groups[i]);
		if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
			continue;
		size_t count = MIN(tam_jtree_array_length(entries), GROUP_LIMIT);
		for (size_t j = 0; j < count; j++)
			if (!strcmp(entry_id(tam_jtree_array_get_idx(entries, j)), "fred.clock"))
				return true;
	}
	return false;
}

void update_clock(void)
{
	if (!clock_update(clock_entry(), clock_enabled()))
		return;
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		for (size_t j = 0; j < dock->panel_count; j++) {
			if (dock->panels[j].kind != PANEL_CLOCK)
				continue;
			atom_widget *widget = dock->panels[j].widget;
			atom_button_text_set(widget, clock_label());
		}
	}
}

bool control_on_bar(const struct dock *dock, const char *id)
{
	for (size_t i = 0; i < dock->control_count; i++)
		if (!strcmp(dock->controls[i], id))
			return !dock->control_displaced[i];
	return false;
}

static bool attention_wanted(const struct dock *dock, size_t index)
{
	const enum panel_kind kind = attention[index].kind;
	if (control_on_bar(dock, attention[index].id))
		return false;
	/* Its open panel keeps it: reading the notifications clears them. */
	return dock->selected == (int)kind ||
		(kind == PANEL_NOTIFY ? notify_unseen() > 0 :
		kind == PANEL_POWER ? power_low() :
		kind == PANEL_AUDIO ? audio_muted() : network_down());
}

static void update_attention(struct dock *dock)
{
	for (size_t i = 0; i < ATTENTION_COUNT; i++)
		if (dock->attention[i])
			atom_visible_set(dock->attention[i], attention_wanted(dock, i));
}

/* Whether the bar shows this widget of a panel now. */
bool item_shown(struct dock *dock, atom_widget *widget)
{
	for (size_t i = 0; i < ATTENTION_COUNT; i++)
		if (dock->attention[i] == widget)
			return attention_wanted(dock, i);
	for (size_t i = 0; i < dock->control_count; i++)
		if (dock->control_widgets[i] == widget)
			return control_wanted(dock, i) && !dock->control_displaced[i];
	return true;
}

static const char *item_style(bool selected, bool alert)
{
	if (selected)
		return alert ? "dock-selected-danger" : "dock-selected";
	return alert ? "danger" : "flat";
}

bool in_shown_row(const struct dock *dock, atom_widget *widget)
{
	while (widget && widget != dock->shown)
		widget = atom_parent(widget);
	return widget != NULL;
}

/* Draw the dock's bar items for dock->selected. The gear stands in for an
 * item that the bar does not show. */
static void mark_selected(struct dock *dock)
{
	bool shown = dock->selected == PANEL_NONE || dock->selected == SELECT_RECORDING;
	for (size_t j = 0; j < dock->panel_count && !shown; j++)
		shown = dock->selected == (int)dock->panels[j].kind &&
			in_shown_row(dock, dock->panels[j].widget) &&
			item_shown(dock, dock->panels[j].widget);
	dock->marked_system = !shown;
	for (size_t j = 0; j < dock->panel_count; j++) {
		const enum panel_kind kind = dock->panels[j].kind;
		const bool on = dock->selected == (int)kind ||
			(kind == PANEL_SYSTEM && dock->marked_system);
		if (kind == PANEL_TRAY)
			tray_bar_select(dock->panels[j].widget, on);
		else if (is_applet(kind) && applet_uses_canvas(kind - PANEL_APPLET))
			atom_canvas_redraw(dock->panels[j].widget);
		else
			atom_style(dock->panels[j].widget, item_style(on,
				is_applet(kind) && applet_alert(kind - PANEL_APPLET)));
	}
}

/* Selecting needs this dock's panel to be open; PANEL_NONE always applies. */
void select_item(struct dock *dock, int item)
{
	if (item != PANEL_NONE && popup_dock() != dock)
		return;
	const int before = dock->selected;
	dock->selected = item;
	if (before == item || !dock->window)
		return;
	update_attention(dock);
	mark_selected(dock);
	design_status_changed();
	if (before == SELECT_RECORDING || item == SELECT_RECORDING)
		bar_widgets_recording_select(dock->recording_button,
			item == SELECT_RECORDING);
}

/* A panel's items follow its state. label is NULL when they draw themselves. */
static void items_changed(enum panel_kind kind, const char *label)
{
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		for (size_t j = 0; j < dock->panel_count; j++) {
			if (dock->panels[j].kind != kind)
				continue;
			atom_widget *widget = dock->panels[j].widget;
			atom_visible_set(widget, item_shown(dock, widget));
			if (is_applet(kind) && applet_uses_canvas(kind - PANEL_APPLET))
				applet_icon_sync(widget, kind - PANEL_APPLET);
			else if (label)
				atom_button_text_set(widget, label);
			else
				tray_bar_sync(widget);
			if (is_applet(kind) && !applet_uses_canvas(kind - PANEL_APPLET))
				atom_style(widget, item_style(dock->selected == (int)kind,
					applet_alert(kind - PANEL_APPLET)));
		}
	}
	system_panel_changed();
	design_status_changed();
}

void applet_item_changed(enum applet applet)
{
	items_changed(PANEL_APPLET + applet, applet_label(applet));
}

void network_changed(void) { items_changed(PANEL_NETWORK, network_label()); }
void bluetooth_changed(void) { items_changed(PANEL_BLUETOOTH, bluetooth_label()); }
void audio_changed(void) { items_changed(PANEL_AUDIO, audio_label()); }
void display_changed(void) { items_changed(PANEL_DISPLAY, display_label()); }
void tray_changed(void) { items_changed(PANEL_TRAY, NULL); }
void power_changed(void) { items_changed(PANEL_POWER, power_label()); }

void notify_changed(void)
{
	static bool silenced;
	items_changed(PANEL_NOTIFY, notify_label());
	notify_panel_refresh();
	if (silenced != notify_silenced()) {
		silenced = notify_silenced();
		bar_widgets_refresh(true);
	}
}

/* Persist the power percentage toggle. */
bool power_request_save(void)
{
	tam_jtree *values = power_settings_values();
	bool saved = save_settings(POWER_ID, values);
	tam_jtree_put(values);
	return saved;
}

/* Persist tray pin/hide changes. */
bool tray_request_save(void)
{
	tam_jtree *values = tray_settings_values();
	bool saved = save_settings(TRAY_ID, values);
	tam_jtree_put(values);
	return saved;
}

void dock_closed(atom_widget *widget, void *data)
{
	struct dock *dock = data;
	if (popup_dock() == dock)
		close_menu();
	if (dock->hover_open_timer)
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
	dock->hover_open_timer = 0;
	if (dock->hover_close_timer)
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_close_timer);
	dock->hover_close_timer = 0;
	dock->menu_ephemeral = false;
	dock->popup_inside = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	dock->selected = PANEL_NONE;
	dock->recording_button = NULL;
	dock->panel_count = 0;
	dock->control_count = 0;
	dock->system = NULL;
	memset(dock->attention, 0, sizeof(dock->attention));
	dock->attention_added = false;
	memset(dock->control_displaced, 0, sizeof(dock->control_displaced));
	dock->window = NULL;
	atom_del(widget);
}

atom_widget *add_go(struct dock *dock, atom_widget *row)
{
	atom_widget *go = atom_button_add(row, "Go");
	if (go)
		atom_style(go, "flat");
	return go ? register_panel(dock, go, PANEL_GO) : NULL;
}

/* The bar window has no padding, so its rows fill the bar's height and
 * the controls center vertically. A small end piece keeps the old inset
 * from the screen edges; with the row spacing it makes 10 pixels. */
atom_widget *edge_add(struct dock *dock, atom_widget *row)
{
	atom_widget *edge = atom_box_add(row, ATOM_HORIZONTAL);
	if (edge) {
		atom_box_padding_set(edge, 0);
		atom_min_size(edge, 2, 0);
		atom_data_set(edge, dock);
	}
	return edge;
}

atom_widget *gap_add(atom_widget *row)
{
	atom_widget *gap = atom_box_add(row, ATOM_HORIZONTAL);
	atom_box_padding_set(gap, 0);
	atom_expand(gap, 1, 1);
	return gap;
}

/* A center group without a rendered anchor is centered as a unit. */
static bool has_center_anchor(void)
{
	tam_jtree *sections = member(layout, "layout");
	if (!sections)
		return true;
	tam_jtree *entries = member(sections, "center");
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return false;
	const char *wanted = string(layout, "centerAnchor");
	for (size_t i = 0; i < tam_jtree_array_length(entries) && i < GROUP_LIMIT; i++) {
		const char *id = entry_id(tam_jtree_array_get_idx(entries, i));
		if (strcmp(id, "fred.clock") == 0)
			return true;
		if (strcmp(id, wanted) == 0) {
			if (!strcmp(id, "fred.workspaces") || !strcmp(id, "fred.tamversion") ||
			    applet_find(id) >= 0 ||
			    !strcmp(id, NETWORK_ID) || !strcmp(id, BLUETOOTH_ID) ||
			    !strcmp(id, AUDIO_ID) || !strcmp(id, DISPLAY_ID) ||
			    !strcmp(id, TRAY_ID) || !strcmp(id, POWER_ID) ||
			    !strcmp(id, NOTIFY_ID) ||
			    !strcmp(id, KEYBOARD_LAYOUT_ID) || !strcmp(id, KEYBOARD_EXPLORER_ID) ||
			    !strcmp(id, SYSTEM_ID))
				return true;
			GDesktopAppInfo *app = pin_info(id);
			if (app) {
				g_object_unref(app);
				return true;
			}
		}
	}
	return false;
}

/* Test hook: with TAMLINUX_DOCK_ROW_LOG set, record what each bar had no room
 * for as "output width", then "full" or the IDs in the order they left. */
static void log_bar_row(struct dock *dock, int width, const char *left)
{
	const char *path = getenv("TAMLINUX_DOCK_ROW_LOG");
	FILE *log = path && *path ? fopen(path, "a") : NULL;
	if (!log)
		return;
	fprintf(log, "%s %d %s\n", dock->output.name, width, *left ? left : "full");
	fclose(log);
}

/* What a narrow display does without, first to last. The gear's page always
 * has the first group, so nothing is lost with them. Programs pinned to the
 * bar leave before the weather. The version and the clock go only where the
 * gear would have no room otherwise, on a display under about 640. Go, the
 * workspaces and the gear never leave. */
static const char *const leaving[] = {
	"fred.sysinfo", "fred.monitor", KEYBOARD_EXPLORER_ID, KEYBOARD_LAYOUT_ID, DISPLAY_ID,
	BLUETOOTH_ID, TRAY_ID, AUDIO_ID, NETWORK_ID, NOTIFY_ID, POWER_ID,
	"fred.tides", "fred.agents", "app:", "fred.weather", "tamlinux.indicators",
	"fred.tamversion", "fred.clock",
};

static void set_displaced(struct dock *dock, size_t index, bool displaced)
{
	atom_widget *widget = dock->control_widgets[index];
	dock->control_displaced[index] = displaced;
	if (!strcmp(dock->controls[index], "tamlinux.indicators"))
		bar_widgets_room(widget, !displaced);
	else if (strcmp(dock->controls[index], "fred.workspaces") != 0)
		atom_visible_set(widget, control_wanted(dock, index) && !displaced);
}

static void fit_items(struct dock *dock, int width)
{
	bool before[CONTROL_LIMIT];
	memcpy(before, dock->control_displaced, sizeof(before));
	for (size_t i = 0; i < dock->control_count; i++)
		set_displaced(dock, i, false);
	update_attention(dock);
	g_autoptr(GString) left = g_string_new(NULL);
	/* Visit each priority once. Among equal priorities the rightmost goes first. */
	bool fits = atom_box_fits(dock->row, width, false);
	for (size_t i = 0; !fits && i < G_N_ELEMENTS(leaving); i++) {
		bool pinned = !strcmp(leaving[i], "app:");
		for (size_t j = dock->control_count; !fits && j-- > 0;) {
			const char *id = dock->controls[j];
			if (pinned ? strncmp(id, "app:", 4) : strcmp(id, leaving[i]))
				continue;
			set_displaced(dock, j, true);
			/* Muted sound still has to show once its own item is gone. */
			update_attention(dock);
			g_string_append_printf(left, "%s%s", left->len ? "," : "", id);
			fits = atom_box_fits(dock->row, width, false);
		}
	}
	log_bar_row(dock, width, left->str);
	if (memcmp(before, dock->control_displaced, dock->control_count * sizeof(*before)) != 0)
		mark_selected(dock);
}

#ifdef DOCK_DESIGNS
#include "dock-designs.h"
#endif

static void prepare_bar(atom_widget *window, int width, void *data)
{
	(void)window;
	struct dock *dock = data;
	atom_widget *row = design_row(dock, width);
	if (!row) {
		row = dock->row;
		fit_items(dock, width);
		/* Without the center's own anchor, center on the clock. */
		const size_t index = dock->anchor_index;
		const bool shown = index == SIZE_MAX ||
			(control_wanted(dock, index) && !dock->control_displaced[index]);
		if (dock->anchor_shown != shown) {
			dock->anchor_shown = shown;
			atom_box_center_on(row, shown ? dock->bar_anchor : dock->clock_anchor,
				dock->gap_left, dock->gap_right);
		}
	}
	if (row == dock->shown)
		return;
	if (popup_dock() == dock)
		close_menu();
	atom_visible_set(dock->shown, false);
	atom_visible_set(row, true);
	dock->shown = row;
}


bool add_dock(struct dock *dock)
{
	unsigned edge = bottom ? ATOM_ANCHOR_BOTTOM : ATOM_ANCHOR_TOP;
	dock->window = atom_layer_add("org.tamlinux.dock", dock->output.id,
		ATOM_LAYER_TOP, edge, 0, BAR_HEIGHT);
	if (!dock->window)
		return false;
	atom_layer_exclusive_zone_set(dock->window, exclusive ? BAR_HEIGHT : 0);
	atom_style(dock->window, "dock-bar");
	atom_on(dock->window, ATOM_CLOSE, dock_closed, dock);
	atom_win_button_press_set(dock->window, bar_press, dock);
	atom_win_widget_hover_set(dock->window, bar_widget_hover, dock);
	dock->anchor_index = SIZE_MAX;
	dock->row = atom_box_add(dock->window, ATOM_HORIZONTAL);
	if (!dock->row) {
		dock_closed(dock->window, dock);
		return false;
	}
	atom_box_spacing_set(dock->row, 8);
	edge_add(dock, dock->row);
	add_go(dock, dock->row);
	add_group(dock, dock->row, 0);
	dock->gap_left = gap_add(dock->row);
	dock->center = dock->clock_anchor = NULL;
	atom_widget *anchor;
	if (has_center_anchor()) {
		anchor = add_group(dock, dock->row, 1);
	} else {
		dock->center = atom_box_add(dock->row, ATOM_HORIZONTAL);
		atom_box_padding_set(dock->center, 0);
		atom_box_spacing_set(dock->center, 8);
		size_t before_center = dock->control_count;
		if (dock->center)
			add_group(dock, dock->center, 1);
		anchor = dock->control_count != before_center ? dock->center : NULL;
	}
	dock->gap_right = gap_add(dock->row);
	if (!group_has(2, "fred.agents"))
		add_attention(dock, dock->row);
	add_group(dock, dock->row, 2);
	/* The gear is always there. A layout that names it chooses the place. */
	if (!dock->system)
		add_system(dock, dock->row);
	edge_add(dock, dock->row);
	dock->bar_anchor = anchor;
	dock->anchor_shown = true;
	atom_box_center_on(dock->row, anchor, dock->gap_left, dock->gap_right);
	dock->shown = dock->row;
#ifdef DOCK_DESIGNS
	add_design_rows(dock);
#endif
	atom_win_prepare_layout_set(dock->window, prepare_bar, dock);
	return true;
}
