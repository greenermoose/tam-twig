/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_MENU_MODEL_H
#define DOCK_MENU_MODEL_H

#include <stdbool.h>
#include <tam_jtree.h>

struct menu_model;
struct menu_model *menu_model_new(const char *defaults, const char *extension);
void menu_model_free(struct menu_model *model);
bool menu_model_refresh(struct menu_model *model);
tam_jtree *menu_model_rows(const struct menu_model *model);
unsigned menu_model_revision(const struct menu_model *model);

enum menu_hidden_edit {
	MENU_HIDDEN_KEEP = 0,
	MENU_HIDDEN_HIDE = 1,
	MENU_HIDDEN_SHOW = 2,
};

struct menu_shortcut_edit {
	const char *id; /* NULL to add */
	const char *label; /* NULL to remove */
	const char *field; /* program, action, desktop, target, or NULL to keep the destination */
	const char *destination;
	const char *const *flags; /* NULL-terminated argv list when field == "program" */
	const char *const *env; /* NULL-terminated KEY=VALUE list when field == "program" */
	unsigned workspace; /* 0 = focused workspace, 1..9 = explicit tag */
	enum menu_hidden_edit hidden; /* keep, hide ("hidden": true), or show */
};

/* Returns an error message, or NULL when the extension has been written. */
const char *menu_model_save_shortcut(struct menu_model *model, unsigned revision,
	const struct menu_shortcut_edit *edit);
const char *menu_model_move_shortcut(struct menu_model *model, unsigned revision,
	const char *id, int delta);
const char *menu_model_set_follow_workspace(struct menu_model *model, unsigned revision,
	bool follow);
bool menu_quicklaunch_power_copy(const char *id);
bool menu_valid_env_name(const char *name, size_t len);
bool menu_valid_program(const char *path);
bool menu_desktop_id(const char *id);
tam_jtree *menu_member(tam_jtree *object, const char *key);
const char *menu_string(tam_jtree *object, const char *key);
const char *menu_resolve(tam_jtree *rows, const char *input);
bool menu_descendant(tam_jtree *rows, const char *id, const char *parent);
bool menu_matches(tam_jtree *row, const char *id, const char *label, const char *query);
bool menu_visible(tam_jtree *rows, tam_jtree *guards, const char *id);
#endif
