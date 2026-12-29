/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TRAY_PRIVATE_H
#define TRAY_PRIVATE_H
#define _GNU_SOURCE
#include "tray-widget.h"
#include "dock-util.h"
#include "dock-data.h"
#include <sys/param.h>

#include "dock-bus.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam.h>
#include <unistd.h>

#define TRAY_VERSION "0.3.8"
#define ICON_PX 22
#define SLOT_PX 28
#define PANEL_POLL_MS 2000
#define DBUS_TIMEOUT_MS 2000
#define ITEM_LIMIT 64
#define PIXMAP_LIMIT (512 * 512)

#define WATCHER_BUS "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define WATCHER_IFACE "org.kde.StatusNotifierWatcher"
#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define PROPS_IFACE "org.freedesktop.DBus.Properties"
#define MENU_IFACE "com.canonical.dbusmenu"
#define DEFAULT_ITEM_PATH "/StatusNotifierItem"

struct tray_icon {
	uint32_t *px; /* ICON_PX x ICON_PX, host order 0xAARRGGBB, not premultiplied */
};

struct tray_item {
	char *owner;
	tam_dbus_id_t owner_watch, signal, request;
	char *service;
	char *path;
	char *id;
	char *title;
	char *status; /* Active, Passive or NeedsAttention */
	char *category;
	bool item_is_menu;
	char *menu_path;
	struct tray_icon icon;
	struct tray_icon overlay;
	struct tray_icon attention;
	bool has_icon;
};

struct tray_menu {
	int id;
	char *label;
	bool separator;
	bool enabled;
	bool visible;
	char *toggle; /* checkmark, radio or empty */
	int toggle_state;
	dock_list *children; /* struct tray_menu* */
};

struct menu_view {
	struct tray_menu *root;
	dock_list *stack; /* struct tray_menu*, submenu drill-down */
	char *service;
	char *path;
	char *title; /* item title, to hide the duplicated root row */
};

struct tray_panel_view {
	atom_widget *root;
	atom_widget *content;
	void (*close_cb)(void);
};

struct tray_state {
	void (*changed_cb)(void);
	bool enabled;
	bool offline;
	char *tooltip;
	dock_list *items; /* struct tray_item* */
	dock_list *pinned; /* char*, settings order */
	dock_list *hidden; /* char* */
	bool dropbox_in_layout;
	struct menu_view *open_menu_view;
	struct tray_panel_view *open_panel;
	struct dock_bus tray_bus;
	char *watcher_owner;
	tam_dbus_id_t watcher_signal, watcher_request, host_request, host_object;
	tam_dbus_id_t menu_request;
	struct tray_item *menu_item;
	char host_name[80];
	int panel_timer;
};

extern struct tray_state tray;

/* tray-widget.c */
void tray_split_service_path(const char *registered, char **service,
	char **path);
void tray_start_bus(void);
void tray_stop_bus(void);
void tray_load_fixture(void);
struct tray_item *tray_nth_item(tam_vec_t *b, size_t at);
void tray_activate_item(struct tray_item *item, int x, int y);
void tray_secondary_item(struct tray_item *item, int x, int y);
void tray_scroll_item(struct tray_item *item, int delta);
struct tray_menu *tray_menu_new(int id);
struct tray_menu *tray_parse_layout(DBusMessageIter *node, unsigned depth,
	unsigned *budget);
void tray_free_menu_view(struct menu_view *view);
void tray_clear_menu(void);
bool tray_fetch_menu(struct tray_item *item);
void tray_send_menu_event(struct tray_menu *row);
struct tray_menu *tray_menu_level(void);
int tray_all_index_of(const struct tray_item *item);

/* tray-model.c */
bool tray_item_named(const char *id, const char *title, const char *name);
bool tray_layout_has_widget(tam_jtree *layout, const char *id);
bool tray_owned_by_shell(const struct tray_item *item, bool has_dropbox);
bool tray_list_has(dock_list *list, const char *id);
tam_vec_t *tray_bucket(bool want_pinned, bool want_all);
void tray_free_icon(struct tray_icon *icon);
void tray_free_item(struct tray_item *item);
void tray_free_item_data(void *data);
void tray_free_menu_data(void *data);
void tray_free_menu(struct tray_menu *menu);
bool tray_decode_pixmap(DBusMessageIter *list, struct tray_icon *out);
void tray_placeholder_icon(const char *id, struct tray_icon *out);
const char *tray_item_name(const struct tray_item *item);
void tray_publish(void);
void tray_parse_settings(tam_jtree *settings);

/* tray-panel.c */
void tray_render_panel(void);

#endif
