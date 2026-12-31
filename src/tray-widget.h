/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_TRAY_WIDGET_H
#define DOCK_TRAY_WIDGET_H

#include <atom/atom.h>
#include <tam_jtree.h>
#include <stdbool.h>
#include <stddef.h>

#define TRAY_ID "tamlinux.tray"
/* Nerd Font tray glyph for the gear's page. The bar itself draws live
 * item icons on a canvas. Seat proofs check input, not glyphs. */
#define TRAY_GLYPH "\xf3\xb0\xad\xb7"

/* Popup actions the bar canvas needs from dock-panels.c. The anchor x is in
 * logical window pixels; dock-panels.c owns the bar geometry. */
struct tray_actions {
	void *dock;
	bool (*popup)(void *dock, atom_widget *anchor, int x);
	void (*show_panel)(void *dock);
	void (*show_menu)(void *dock, size_t index);
};

void tray_start(void (*changed)(void));
void tray_stop(void);
void tray_update(tam_jtree *settings, tam_jtree *layout, bool enabled);
bool tray_visible(void);
const char *tray_label(void);
const char *tray_tooltip(void);
void tray_refresh(void);

/* The dock persists settings for the tray. */
bool tray_request_save(void);
/* Pin and hide toggles. Persist through dock-bar.c save; returns false when
 * the id is unknown. */
bool tray_toggle_pin(const char *id);
bool tray_toggle_hide(const char *id);
tam_jtree *tray_settings_values(void);
/* Bar canvas showing pinned icons plus a drawer chevron. Input is handled
 * inside through actions; dock-bar.c only creates and syncs it. */
atom_widget *tray_bar_add(atom_widget *row, const struct tray_actions *actions);
void tray_bar_sync(atom_widget *canvas);
/* Draw this tray item as the owner of the open panel, or not. */
void tray_bar_select(atom_widget *canvas, bool selected);
/* Handle a press on a pinned tray icon at window-logical x. Returns false
 * when x is over the chevron or empty tray area. */
bool tray_bar_handle_item(atom_widget *canvas, int logical_x,
	enum atom_pointer_button button, void (*dismiss_cb)(void));
bool tray_panel(atom_widget *parent, void (*close_cb)(void));
bool tray_menu_panel(atom_widget *parent, void (*close_cb)(void), size_t index);

#endif
