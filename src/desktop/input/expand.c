// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L
#include "expand.h"
#include <string.h>
#include <time.h>

/* The protocol does not say where the editor's text starts. A client that
   cuts it off does so near the 4000 byte limit, so a much shorter text
   before the cursor is taken to begin the document. */
#define START_MAX 2000u

static char typed[EXPAND_TOKEN_MAX];
static size_t typed_len;
/* The editor's text before the cursor. */
static char before[EXPAND_TEXT_MAX + 1], next_before[EXPAND_TEXT_MAX + 1];
static size_t before_len, next_len;
static bool have, selected, next_selected, fresh;

void expand_break(void) { typed_len = 0; }

void expand_forget(void) {
  typed_len = before_len = next_len = 0;
  have = selected = fresh = false;
}

void expand_typed(const char *text, size_t len) {
  if (len > EXPAND_TOKEN_MAX) {
    typed_len = 0;
    return;
  }
  if (typed_len + len > EXPAND_TOKEN_MAX) {
    size_t drop = typed_len + len - EXPAND_TOKEN_MAX;
    memmove(typed, typed + drop, typed_len - drop);
    typed_len -= drop;
  }
  memcpy(typed + typed_len, text, len);
  typed_len += len;
}

void expand_erase(void) {
  while (typed_len && ((unsigned char)typed[--typed_len] & 0xc0) == 0x80) {
  }
}

void expand_surrounding(const char *text, uint32_t cursor, uint32_t anchor) {
  size_t len = strlen(text);
  if (len > EXPAND_TEXT_MAX || cursor > len || anchor > len) {
    next_len = 0;
    next_selected = true;
  } else {
    memcpy(next_before, text, cursor);
    next_len = cursor;
    next_selected = cursor != anchor;
  }
  fresh = true;
}

/* The editor may lag behind the keys, so its text ends with the start of
   the typed word. Text that does not means the cursor moved. */
static bool follows(void) {
  for (size_t n = typed_len; n; n--)
    if (n <= before_len && !memcmp(before + before_len - n, typed, n))
      return true;
  return !typed_len;
}

void expand_done(void) {
  if (!fresh)
    return;
  fresh = false;
  /* The compositor repeats unchanged text with other state. */
  bool same = have && selected == next_selected && before_len == next_len &&
              !memcmp(before, next_before, next_len);
  have = true;
  if (same)
    return;
  memcpy(before, next_before, next_len);
  before_len = next_len;
  selected = next_selected;
  if (selected || !follows())
    typed_len = 0;
}

bool expand_ends(const char *token) {
  size_t n = strlen(token);
  return have && !selected && n <= before_len &&
         !memcmp(before + before_len - n, token, n);
}

/* A terminal would run each line of a multiline result. */
static bool multiline(const struct tam_action_expansion *x) {
  if (strpbrk(x->text, "\r\n"))
    return true;
  for (size_t i = 0; i < x->field_count; i++)
    for (size_t c = 0; c < x->fields[i].choice_count; c++)
      if (x->fields[i].choices && strpbrk(x->fields[i].choices[c], "\r\n"))
        return true;
  return false;
}

enum expand_result expand_match(const tam_actions_t *set, bool terminal,
                                struct expansion *out) {
  struct tam_action_token_match m;
  if (!have || selected ||
      !tam_actions_lookup_token(set, before, before_len,
                                before_len < START_MAX, &m))
    return EXPAND_NONE;
  if (m.len > typed_len ||
      memcmp(typed + typed_len - m.len, before + m.start, m.len))
    return EXPAND_NONE;
  time_t now = time(NULL);
  struct tm local;
  struct tam_action_expansion x = {0};
  if (!localtime_r(&now, &local) ||
      tam_actions_expand(m.entry, &local, &x, NULL))
    return EXPAND_NONE;
  if (x.len >= EXPAND_TEXT_MAX || (terminal && multiline(&x))) {
    tam_actions_expansion_free(&x);
    return EXPAND_NONE;
  }
  out->remove = (uint32_t)m.len;
  typed_len = 0;
  if (x.field_count) {
    memcpy(out->token, before + m.start, m.len);
    out->token[m.len] = '\0';
    out->fields = x;
    return EXPAND_FIELDS;
  }
  memcpy(out->text, x.text, x.len);
  memcpy(out->text + x.len, " ", 2);
  tam_actions_expansion_free(&x);
  return EXPAND_TEXT;
}
