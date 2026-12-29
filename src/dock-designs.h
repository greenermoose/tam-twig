/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dock designs shown by a workshop (tam-workshop-showcase). main.c includes
 * this only for tam-dock-designs, a second build of the same sources; none
 * of it is in tam-dock. TAM_DOCK_DESIGN names the design.
 *
 * A design replaces the dock's row with its own, widest first. Each row has
 * Go, the workspaces, the time, the version and one System item, so none of
 * them ever leaves the bar. The dock's own row stays, hidden: it keeps
 * every widget running and up to date.
 *
 * This file has what the designs share. Each design is a file in designs/. */

enum { DESIGN_ROWS = 4, DESIGN_TEXT = 192 };

struct design {
	const char *name;
	size_t rows;
	/* Fill a row. level 0 is the widest. */
	bool (*fill)(struct dock *dock, atom_widget *row, size_t level);
	/* System's panel, inside dock->menu_parent. pick does what choosing an
	 * item in it does. */
	void (*show)(struct dock *dock);
	void (*pick)(enum system_item item, void *dock);
	int width, height; /* of the panel; height 0 fits its page */
};

struct design_row {
	atom_widget *row, *system, *notify, *power, *recording;
};

static struct design_row design_rows[MAX_OUTPUTS][DESIGN_ROWS];

/* The open System panel. Everything in it goes when body does. */
static struct {
	struct dock *dock;
	atom_widget *body, *side, *section;
	atom_widget *item[SYSTEM_ITEMS], *state[SYSTEM_ITEMS];
	size_t shown;
} system_ui;

/* ------------------------------------------------------- System's panel */

static void system_gone(atom_widget *body, void *data)
{
	(void)data;
	if (system_ui.body == body)
		memset(&system_ui, 0, sizeof(system_ui));
}

/* A new, empty body for System's own page. */
static atom_widget *system_page(struct dock *dock)
{
	if (dock->menu)
		atom_win_key_filter_set(dock->menu, popup_key_filter, dock);
	atom_widget *body = panel_page(dock, false);
	if (!body || atom_on(body, ATOM_DESTROY, system_gone, NULL) != 0) {
		close_menu();
		return NULL;
	}
	size_card(dock, design_now()->width, design_now()->height);
	system_ui.dock = dock;
	system_ui.body = body;
	system_ui.shown = SYSTEM_ITEMS;
	return body;
}

static void design_show(struct dock *dock) { design_now()->show(dock); }
static int design_width(void) { return design_now()->width; }

/* ------------------------------------------------------------- the rows */

static struct design_row *row_of(struct dock *dock, size_t level)
{
	return &design_rows[dock - docks][level];
}

static void system_label(char *text, size_t size)
{
	snprintf(text, size, "%s  %s  System", network_label(), audio_label());
}

/* Go, the workspaces and the inset, at the left of every row. */
static bool add_row_start(struct dock *dock, atom_widget *row, unsigned titles)
{
	return edge_add(dock, row) && add_go(dock, row) && (titles ?
		bar_widgets_add_titled(row, dock->output.name, titles, &dock->frozen) :
		add_control(dock, row, "fred.workspaces"));
}

/* What needs attention, then System, at the right of every row. */
static bool add_row_end(struct dock *dock, atom_widget *row, size_t level)
{
	struct design_row *it = row_of(dock, level);
	char text[DESIGN_TEXT];
	it->recording = bar_widgets_add_recording(row, &dock->frozen, show_recording, dock);
	it->power = add_control(dock, row, POWER_ID);
	it->notify = add_control(dock, row, NOTIFY_ID);
	system_label(text, sizeof(text));
	atom_widget *system = atom_button_add(row, text);
	if (!it->recording || !it->power || !it->notify || !system)
		return false;
	atom_style(system, "flat");
	it->system = register_panel(dock, system, PANEL_SYSTEM);
	return it->system && edge_add(dock, row);
}

/* Something the designs show has changed. */
static void design_status_changed(void)
{
	const struct design *design = design_now();
	if (!design)
		return;
	char text[DESIGN_TEXT];
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		for (size_t level = 0; dock->window && level < design->rows; level++) {
			struct design_row *it = &design_rows[i][level];
			if (!it->system)
				continue;
			system_label(text, sizeof(text));
			atom_button_text_set(it->system, text);
			/* Reading the notifications must not take away the item
			 * that their panel hangs from. */
			if (notify_unseen() || popup_dock() != dock)
				atom_visible_set(it->notify, notify_unseen() > 0);
			atom_visible_set(it->power, power_low());
		}
	}
	for (size_t i = 0; system_ui.body && i < SYSTEM_ITEMS; i++) {
		if (!system_ui.state[i])
			continue;
		system_item_state(i, text, sizeof(text));
		atom_label_text_set(system_ui.state[i], text);
	}
}

static void add_design_rows(struct dock *dock)
{
	const struct design *design = design_now();
	memset(design_rows[dock - docks], 0, sizeof(design_rows[0]));
	for (size_t level = 0; design && level < design->rows; level++) {
		atom_widget *row = atom_box_add(dock->window, ATOM_HORIZONTAL);
		if (!row)
			return;
		atom_box_spacing_set(row, 8);
		atom_visible_set(row, false);
		const size_t panels = dock->panel_count;
		if (design->fill(dock, row, level)) {
			row_of(dock, level)->row = row;
			continue;
		}
		dock->panel_count = panels;
		memset(row_of(dock, level), 0, sizeof(struct design_row));
		atom_del(row);
	}
	design_status_changed();
}

/* The widest row that fits. The last one stays even where it does not, so
 * nothing required ever moves into a menu. */
static atom_widget *design_row(struct dock *dock, int width)
{
	const struct design *design = design_now();
	atom_widget *row = NULL;
	for (size_t level = 0; design && level < design->rows; level++) {
		atom_widget *next = row_of(dock, level)->row;
		if (!next)
			continue;
		/* A window's new title must not close the open panel. */
		if (next == dock->shown && popup_dock() == dock)
			return next;
		if (!row || !atom_box_fits(row, width, false))
			row = next;
	}
	return row;
}

#include "designs/essentials.h"
#include "designs/windows.h"

static const struct design *design_now(void)
{
	static const struct design *const all[] = { &essentials_design, &windows_design };
	const char *name = g_getenv("TAM_DOCK_DESIGN");
	for (size_t i = 0; i < G_N_ELEMENTS(all); i++)
		if (g_strcmp0(name, all[i]->name) == 0)
			return all[i];
	return NULL;
}
