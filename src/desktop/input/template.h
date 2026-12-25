// SPDX-License-Identifier: GPL-3.0-or-later
/* The fields of one open template. Nothing here talks to Wayland or logs. */
#ifndef TAM_INPUT_TEMPLATE_H
#define TAM_INPUT_TEMPLATE_H

#include "expand.h"

/* Takes `x`, which has at least one field, and leaves it empty. */
void template_open(struct tam_action_expansion *x);
bool template_active(void);
void template_close(void);
/* The next (1) or previous (-1) field by number, wrapping. */
void template_move(int step);
/* The next or previous choice of a choice field. */
void template_cycle(int step);
/* The first edit of a field replaces its default. */
void template_type(const char *text, size_t len);
void template_erase(void);
/* Write the filled text, at most EXPAND_TEXT_MAX bytes, with `pending` shown
   in the current field. `begin` and `end` mark what to highlight. */
size_t template_render(char *out, const char *pending, size_t *begin,
                       size_t *end);

#endif
