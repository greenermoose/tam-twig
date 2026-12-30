/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_DOCK_GO_MENU_H
#define TAM_DOCK_GO_MENU_H

#include <atom/atom.h>
#include <stdbool.h>
#include <stdint.h>
#include <tam_jtree.h>

struct menu_shortcut_edit;

enum {
	GO_MENU_WIDTH = 680,
	GO_MENU_HEIGHT = 580, /* at least, where the display has it */
};

struct go_menu_host {
	tam_jtree *(*catalog)(void);
	unsigned (*catalog_revision)(void);
	const char *(*save_shortcut)(unsigned revision, const struct menu_shortcut_edit *edit);
	const char *(*move_shortcut)(unsigned revision, const char *id, int delta);
	const char *(*set_follow_workspace)(unsigned revision, bool follow);
	void (*run_action)(const char *action, bool capture);
	void (*run_program)(tam_jtree *item);
	void (*close_menu)(void);
	void (*search_changed)(atom_widget *entry, void *owner);
	bool (*popup_key_filter)(atom_widget *window, uint32_t code,
		unsigned mods, const char *keysym, bool pressed, void *owner);
};

struct go_menu_target {
	void *owner;
	atom_widget *window;
	atom_widget *parent;
	atom_widget **body;
	atom_widget **search;
	atom_widget **scroller;
	char **route;
};

void go_menu_init(const struct go_menu_host *host);
void go_menu_open(const struct go_menu_target *target, const char *route);
void go_menu_rebuild(void *owner, const char *text);
void go_menu_closed(void *owner);
bool go_menu_active(void *owner);
bool go_menu_editing(void);

#endif
