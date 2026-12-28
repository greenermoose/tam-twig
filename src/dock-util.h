/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_UTIL_H
#define DOCK_UTIL_H

#include <atom/atom.h>
#include <tam_jtree.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

static inline atom_widget *dock_button_add(atom_widget *parent, const char *text,
	atom_cb cb, void *data)
{
	atom_widget *button = atom_button_add(parent, text);
	if (!button || atom_on(button, ATOM_CLICKED, cb, data) != 0) {
		atom_del(button);
		return NULL;
	}
	return button;
}

/* Progressive bar rows keep the center anchor plus the last keep other
 * controls in layout order. Fills kept[] for count controls; anchor ==
 * SIZE_MAX (or out of range) keeps no anchor. Pure: unit-tested. */
void prog_keep(size_t count, size_t anchor, size_t keep, bool *kept);

char **dock_closed_env(const char *const keys[]);
char *dock_share_dir(const char *rel_path);
char *dock_share_file(const char *rel_path);
char *dock_plugin_helper(const char *plugin_id, const char *rel_path);
char *dock_tam_helper(const char *command);
/* The program that runs the applets: tam-lets beside the dock comes first. */
char *dock_applet_program(void);
/* The tam-pane binary matching the running compositor (TAM_PANE_BIN first). */
char *dock_tam_pane(void);

#endif
