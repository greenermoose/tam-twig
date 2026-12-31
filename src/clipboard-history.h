/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CLIPBOARD_HISTORY_H
#define CLIPBOARD_HISTORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum clipboard_kind {
	CLIPBOARD_TEXT = 0,
	CLIPBOARD_IMAGE,
	CLIPBOARD_FILES,
};

enum clipboard_file_op {
	CLIPBOARD_FILE_COPY = 0,
	CLIPBOARD_FILE_CUT,
};

struct clipboard_entry {
	enum clipboard_kind kind;
	char *text;                    /* CLIPBOARD_TEXT: UTF-8 payload */
	char *path;                    /* CLIPBOARD_IMAGE: path under state_dir/images */
	char *mime;                    /* CLIPBOARD_IMAGE: e.g. image/png */
	char *captured_at;             /* CLIPBOARD_IMAGE: e.g. "Friday 15:42" */
	enum clipboard_file_op file_op;/* CLIPBOARD_FILES: COPY or CUT */
	char **paths;                  /* CLIPBOARD_FILES: NULL-terminated decoded absolute paths */
	size_t path_count;             /* CLIPBOARD_FILES: number of entries in paths */
};

struct clipboard_store;

/* Pure-C store API (also used directly by unit tests). */
struct clipboard_store *clipboard_store_new(const char *state_dir, size_t max_entries);
void clipboard_store_free(struct clipboard_store *store);
bool clipboard_store_load(struct clipboard_store *store);
bool clipboard_store_save(struct clipboard_store *store);
size_t clipboard_store_count(const struct clipboard_store *store);
const struct clipboard_entry *clipboard_store_get(const struct clipboard_store *store, size_t index);
bool clipboard_store_add_text(struct clipboard_store *store, const char *text);
bool clipboard_store_add_image_bytes(struct clipboard_store *store, const char *mime,
	const uint8_t *bytes, size_t len, const char *captured_at);
bool clipboard_store_add_files(struct clipboard_store *store, enum clipboard_file_op op,
	const char *const *paths, size_t count);
bool clipboard_store_remove_cut_paths(struct clipboard_store *store,
	const char *const *paths, size_t count);
bool clipboard_store_remove(struct clipboard_store *store, size_t index);
void clipboard_store_clear(struct clipboard_store *store);

/* Parsing, formatting, and search helpers. Caller frees returned strings with g_free(). */
char *clipboard_decode_file_uri(const char *line);
bool clipboard_parse_files_payload(const char *payload, bool is_gnome_copied,
	enum clipboard_file_op *op_out, char ***paths_out, size_t *count_out);
char *clipboard_files_format_uri_list(const struct clipboard_entry *entry);
char *clipboard_entry_preview(const struct clipboard_entry *entry);
char *clipboard_entry_full_text(const struct clipboard_entry *entry);
bool clipboard_entry_matches(const struct clipboard_entry *entry, const char *folded_query);
bool clipboard_entry_is_file_list(const struct clipboard_entry *entry);
bool clipboard_entry_is_single_symlink(const struct clipboard_entry *entry);
char *clipboard_entry_first_url(const struct clipboard_entry *entry);

/* Session singleton + Wayland ext-data-control-v1 watcher. */
void clipboard_history_start(void (*on_change)(void));
void clipboard_history_stop(void);
struct clipboard_store *clipboard_history_store(void);
bool clipboard_history_copy_entry(size_t index);
bool clipboard_history_open_entry(size_t index);
bool clipboard_history_mark_cut_done(const char *const *paths, size_t count);

#endif
