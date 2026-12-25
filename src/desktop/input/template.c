// SPDX-License-Identifier: GPL-3.0-or-later
#include "template.h"
#include <string.h>

/* One tabstop. Its occurrences in the text are mirrors. */
struct slot {
  unsigned number;
  size_t uses, len, choice, choice_count;
  const char *const *choices;
  bool untouched;
  char value[EXPAND_TEXT_MAX + 1];
};

static struct tam_action_expansion open;
static struct slot slots[TAM_ACTIONS_MAX_FIELDS];
static size_t slot_count, current;
/* The bytes outside the fields. */
static size_t literal_len;

static struct slot *find(unsigned number) {
  for (size_t i = 0; i < slot_count; i++)
    if (slots[i].number == number)
      return &slots[i];
  return NULL;
}

bool template_active(void) { return slot_count; }

void template_close(void) {
  tam_actions_expansion_free(&open);
  slot_count = current = literal_len = 0;
}

void template_open(struct tam_action_expansion *x) {
  template_close();
  open = *x;
  memset(x, 0, sizeof *x);
  literal_len = open.len;
  for (size_t i = 0; i < open.field_count; i++) {
    const struct tam_action_field *f = &open.fields[i];
    literal_len -= f->len;
    struct slot *s = find(f->number);
    if (s) {
      s->uses++;
      continue;
    }
    /* Keep the slots in number order. */
    size_t at = slot_count++;
    for (; at && slots[at - 1].number > f->number; at--)
      slots[at] = slots[at - 1];
    s = &slots[at];
    s->number = f->number;
    s->uses = 1;
    s->choice = 0;
    s->choices = f->choices;
    s->choice_count = f->choice_count;
    s->untouched = true;
    s->len = f->len;
    memcpy(s->value, open.text + f->start, f->len);
  }
}

void template_move(int step) {
  if (slot_count)
    current = (current + slot_count + (size_t)step) % slot_count;
}

static size_t total(void) {
  size_t n = literal_len;
  for (size_t i = 0; i < slot_count; i++)
    n += slots[i].uses * slots[i].len;
  return n;
}

/* Whether the current field may become `len` bytes long. */
static bool fits(size_t len) {
  const struct slot *s = &slots[current];
  return total() - s->uses * s->len + s->uses * len <= EXPAND_TEXT_MAX;
}

void template_cycle(int step) {
  struct slot *s = &slots[current];
  if (!s->choice_count)
    return;
  size_t next =
      (s->choice + s->choice_count + (size_t)step) % s->choice_count;
  size_t len = strlen(s->choices[next]);
  if (!fits(len))
    return;
  s->choice = next;
  s->len = len;
  s->untouched = true;
  memcpy(s->value, s->choices[next], len);
}

void template_type(const char *text, size_t len) {
  struct slot *s = &slots[current];
  size_t kept = s->untouched ? 0 : s->len;
  if (!len || len > EXPAND_TEXT_MAX - kept || !fits(kept + len))
    return;
  memcpy(s->value + kept, text, len);
  s->len = kept + len;
  s->untouched = false;
}

void template_erase(void) {
  struct slot *s = &slots[current];
  if (s->untouched)
    s->len = 0;
  else
    while (s->len && ((unsigned char)s->value[--s->len] & 0xc0) == 0x80) {
    }
  s->untouched = false;
}

static size_t append(char *out, size_t n, const char *text, size_t len) {
  if (len > EXPAND_TEXT_MAX - n)
    return n;
  memcpy(out + n, text, len);
  return n + len;
}

size_t template_render(char *out, const char *pending, size_t *begin,
                       size_t *end) {
  size_t n = 0, from = 0;
  bool marked = false;
  *begin = *end = 0;
  for (size_t i = 0; i < open.field_count; i++) {
    const struct tam_action_field *f = &open.fields[i];
    const struct slot *s = find(f->number);
    bool here = !marked && s == &slots[current];
    size_t extra = here ? strlen(pending) : 0;
    n = append(out, n, open.text + from, f->start - from);
    from = f->start + f->len;
    size_t start = n;
    /* Pending keys stand in for a default they are about to replace. */
    if (!(extra && s->untouched))
      n = append(out, n, s->value, s->len);
    n = append(out, n, pending, extra);
    if (here) {
      marked = true;
      *end = n;
      *begin = s->untouched && !extra ? start : n;
    }
  }
  n = append(out, n, open.text + from, open.len - from);
  out[n] = '\0';
  return n;
}
