/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MACRO_PRIVATE_H
#define MACRO_PRIVATE_H
/* tam-macro -- Tamlinux text-expansion macro CLI and injection engine. */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <tam.h>
#include <tam_actions.h>
#include <tam_keymap.h>

#define TAM_MACRO_VERSION "0.5.1"
#define MAX_MACROS        512u
#define MAX_MACRO_TEXT    10000u
#define MAX_MACRO_DESC    512u
#define MAX_REPLACE_STDIN 6000001u

struct macro_item {
	char *key;         /* Uppercase normalized key identity (e.g. "M", "SLASH", "CODE:38") */
	char *xkb;         /* Canonical XKB keysym or code:<N> (e.g. "m", "slash", "BackSpace") */
	char *text;        /* Macro body (UTF-8, no NUL) */
	size_t text_len;
	char *description; /* Trimmed description (UTF-8, no NUL) */
	char *action_id;   /* Optional existing action ID when loaded from actions file */
};

struct macro_list {
	struct macro_item *items;
	size_t count;
	size_t cap;
};

extern const char HELP_TOP[];
extern const char *g_argv0;

struct file_backup {
	char *path;
	bool existed;
	char *data;
	size_t len;
};

/* support.c */
void die_msg(const char *fmt, ...) TAM_PRINTF(1, 2);
void die_usage(const char *fmt, ...) TAM_PRINTF(1, 2);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
void macro_list_free(struct macro_list *list);
void macro_list_push(struct macro_list *list, struct macro_item item);
size_t utf8_char_count(const char *s, size_t len);
char *trim_ascii_dup(const char *s, size_t len);
void trim_inplace(char *s);
void sleep_ms(long ms);
int normalize_key(const char *key, char *xkb_out, size_t xkb_cap,
                         char *id_out, size_t id_cap,
                         char *err, size_t err_cap);
void normalize_key_or_die(const char *key, char *xkb_out, size_t xkb_cap,
                                 char *id_out, size_t id_cap);
void make_macro_action_id(const char *xkb, char *out, size_t cap);
char *get_macros_file(void);
char *get_pane_macros_file(void);
char *get_actions_file(void);
char *lock_path_for(const char *macros_file);
int acquire_lock(const char *lock_path);
void release_lock(int fd);
int atomic_write_file(const char *path, const char *data, size_t len,
                             char *err, size_t err_cap);
char *macro_entry_path(void);
char *cmd_repr(const char *const argv[]);
int checked_pane(const char *const args[], char **stdout_out,
                        char *err, size_t err_cap);
int reload_config(char *err, size_t err_cap);

/* storage.c */
int parse_macro_array_from_reader(tam_json_t *j, struct macro_list *out,
                                         char *err, size_t err_cap);
void load_macros_json_file(const char *path, struct macro_list *out);
char *encode_macros_json(const struct macro_list *list, bool pretty);
char *generated_pane_lua(const struct macro_list *list);
tam_actions_t *load_actions_buf(const char *path, const char *data,
                                       size_t len, char *err, size_t err_cap);
tam_actions_t *load_actions_file_or_die(const char *actions_file);
void extract_macros_from_actions(const tam_actions_t *set,
                                        struct macro_list *out);
int merge_macro_into_actions_buf(const char *src, size_t src_len,
                                        const char *action_id,
                                        const struct macro_item *m,
                                        char **out_buf, size_t *out_len,
                                        char *err, size_t err_cap);
void backup_take(struct file_backup *b, const char *path);
void backup_free(struct file_backup *b);
int backup_restore(const struct file_backup *b, char *err, size_t err_cap);
void commit_legacy_macros(const struct macro_list *list, bool save_json);

/* inject.c */
void inject_text(const char *text, size_t text_len, const char *expected_address);

#endif
