// SPDX-License-Identifier: GPL-3.0-or-later
/* Typed abbreviations: what was typed, what the editor says it holds, and
   when the two agree enough to replace one with an expansion. Nothing here
   is logged. */
#ifndef TAM_INPUT_EXPAND_H
#define TAM_INPUT_EXPAND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <tam_actions.h>

/* The most one Wayland string holds. */
#define EXPAND_TEXT_MAX 4000u
/* The longest typed word, and so the longest token that can match. */
#define EXPAND_TOKEN_MAX 256u

struct expansion {
  uint32_t remove; /* bytes before the cursor */
  char text[EXPAND_TEXT_MAX + 1];
  /* For a template with fields: what it replaces and what to fill in. */
  char token[EXPAND_TOKEN_MAX + 1];
  struct tam_action_expansion fields;
};

enum expand_result { EXPAND_NONE, EXPAND_TEXT, EXPAND_FIELDS };

/* A new or lost editor: forget the typed word and the editor's text. */
void expand_forget(void);
/* A key that types nothing known, such as an arrow or a chord. */
void expand_break(void);
void expand_typed(const char *text, size_t len);
void expand_erase(void);
/* Surrounding text takes effect at the next expand_done(). */
void expand_surrounding(const char *text, uint32_t cursor, uint32_t anchor);
void expand_done(void);
/* True if the text before the cursor ends with `token`, with no selection. */
bool expand_ends(const char *token);
/* Matches when a token ends the text and was just typed. For EXPAND_FIELDS
   the caller owns `out->fields`. */
enum expand_result expand_match(const tam_actions_t *set, bool terminal,
                                struct expansion *out);

#endif
