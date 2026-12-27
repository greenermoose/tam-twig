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
tam_jtree *menu_member(tam_jtree *object, const char *key);
const char *menu_string(tam_jtree *object, const char *key);
const char *menu_resolve(tam_jtree *rows, const char *input);
bool menu_descendant(tam_jtree *rows, const char *id, const char *parent);
bool menu_matches(tam_jtree *row, const char *id, const char *label, const char *query);
bool menu_visible(tam_jtree *rows, tam_jtree *guards, const char *id);
#endif
