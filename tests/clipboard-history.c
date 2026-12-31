/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "clipboard-history.h"

#include <glib.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_text_dedup_cap_and_persistence(void)
{
	char tmpl[] = "/tmp/tam-clip-test.XXXXXX";
	char *dir = mkdtemp(tmpl);
	assert(dir != NULL);

	struct clipboard_store *s = clipboard_store_new(dir, 3);
	assert(clipboard_store_count(s) == 0);
	assert(!clipboard_store_add_text(s, ""));
	assert(!clipboard_store_add_text(s, "   \n\t  "));

	assert(clipboard_store_add_text(s, "alpha"));
	assert(clipboard_store_add_text(s, "beta"));
	assert(clipboard_store_add_text(s, "gamma"));
	assert(clipboard_store_count(s) == 3);
	assert(strcmp(clipboard_store_get(s, 0)->text, "gamma") == 0);

	/* Re-adding an existing item moves it to the top without duplicating. */
	assert(clipboard_store_add_text(s, "alpha"));
	assert(clipboard_store_count(s) == 3);
	assert(strcmp(clipboard_store_get(s, 0)->text, "alpha") == 0);
	assert(strcmp(clipboard_store_get(s, 1)->text, "gamma") == 0);
	assert(strcmp(clipboard_store_get(s, 2)->text, "beta") == 0);

	/* Re-adding the current top item is a no-op. */
	assert(!clipboard_store_add_text(s, "alpha"));

	/* Adding a 4th item evicts the oldest ("beta"). */
	assert(clipboard_store_add_text(s, "delta"));
	assert(clipboard_store_count(s) == 3);
	assert(strcmp(clipboard_store_get(s, 0)->text, "delta") == 0);
	assert(strcmp(clipboard_store_get(s, 2)->text, "gamma") == 0);

	/* Save and reload round-trip. */
	assert(clipboard_store_save(s));
	clipboard_store_free(s);

	struct clipboard_store *s2 = clipboard_store_new(dir, 3);
	assert(clipboard_store_load(s2));
	assert(clipboard_store_count(s2) == 3);
	assert(strcmp(clipboard_store_get(s2, 0)->text, "delta") == 0);
	assert(strcmp(clipboard_store_get(s2, 1)->text, "alpha") == 0);
	assert(strcmp(clipboard_store_get(s2, 2)->text, "gamma") == 0);
	clipboard_store_free(s2);

	g_autofree char *cmd = g_strdup_printf("rm -rf '%s'", dir);
	(void)system(cmd);
}

static void test_images_and_orphan_cleanup(void)
{
	g_autofree char *dir = g_dir_make_tmp("tam-clip-img.XXXXXX", NULL);
	assert(dir != NULL);

	struct clipboard_store *s = clipboard_store_new(dir, 2);
	const uint8_t png1[] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3, 4 };
	const uint8_t png2[] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 5, 6, 7, 8 };

	assert(clipboard_store_add_image_bytes(s, "image/png", png1, sizeof(png1), "Friday 15:40"));
	g_autofree char *path1 = g_strdup(clipboard_store_get(s, 0)->path);
	assert(access(path1, F_OK) == 0);

	g_autofree char *preview = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(preview, "Screenshot from Friday 15:40") == 0);
	assert(clipboard_entry_matches(clipboard_store_get(s, 0), "screenshot"));
	assert(clipboard_entry_matches(clipboard_store_get(s, 0), "friday"));
	assert(!clipboard_entry_matches(clipboard_store_get(s, 0), "nonexistent"));

	assert(clipboard_store_add_image_bytes(s, "image/jpeg", png2, sizeof(png2), "Friday 15:41"));
	g_autofree char *path2 = g_strdup(clipboard_store_get(s, 0)->path);
	assert(access(path2, F_OK) == 0);
	g_autofree char *preview2 = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(preview2, "Image from Friday 15:41") == 0);

	/* Copying an older image brings it to the top with its original time. */
	assert(clipboard_store_add_image_bytes(s, "image/png", png1, sizeof(png1), "Friday 15:50"));
	assert(clipboard_store_count(s) == 2);
	assert(strcmp(clipboard_store_get(s, 0)->path, path1) == 0);
	assert(strcmp(clipboard_store_get(s, 1)->path, path2) == 0);
	g_autofree char *promoted_preview = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(promoted_preview, "Screenshot from Friday 15:40") == 0);

	assert(clipboard_store_save(s));
	clipboard_store_free(s);
	s = clipboard_store_new(dir, 2);
	assert(clipboard_store_load(s));
	assert(clipboard_store_count(s) == 2);
	assert(strcmp(clipboard_store_get(s, 0)->path, path1) == 0);
	assert(strcmp(clipboard_store_get(s, 1)->path, path2) == 0);
	g_autofree char *reloaded_preview = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(reloaded_preview, "Screenshot from Friday 15:40") == 0);

	/* Evicting the older JPEG via cap removes its file from disk. */
	assert(clipboard_store_add_text(s, "note"));
	assert(clipboard_store_count(s) == 2);
	assert(access(path2, F_OK) != 0);
	assert(access(path1, F_OK) == 0);

	/* Clearing removes remaining image file. */
	clipboard_store_clear(s);
	assert(clipboard_store_count(s) == 0);
	assert(access(path1, F_OK) != 0);
	clipboard_store_free(s);

	g_autofree char *cmd = g_strdup_printf("rm -rf '%s'", dir);
	(void)system(cmd);
}

static void test_formatting_and_urls(void)
{
	char tmpl[] = "/tmp/tam-clip-fmt.XXXXXX";
	char *dir = mkdtemp(tmpl);
	assert(dir != NULL);

	struct clipboard_store *s = clipboard_store_new(dir, 10);
	assert(clipboard_store_add_text(s, "file:///home/fred/my%20doc.pdf\n"));
	const struct clipboard_entry *e = clipboard_store_get(s, 0);
	assert(clipboard_entry_is_file_list(e));
	g_autofree char *p1 = clipboard_entry_preview(e);
	assert(strcmp(p1, "my doc.pdf") == 0);
	g_autofree char *f1 = clipboard_entry_full_text(e);
	assert(strcmp(f1, "/home/fred/my doc.pdf") == 0);

	assert(clipboard_store_add_text(s, "file:///tmp/a.txt\nfile:///tmp/b.txt"));
	g_autofree char *p2 = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(p2, "2 files") == 0);

	assert(clipboard_store_add_text(s, "Check https://tamlinux.org/docs for details"));
	g_autofree char *u1 = clipboard_entry_first_url(clipboard_store_get(s, 0));
	assert(u1 && strcmp(u1, "https://tamlinux.org/docs") == 0);

	assert(clipboard_store_add_text(s, "http://a then https://example.org"));
	g_autofree char *first = clipboard_entry_first_url(clipboard_store_get(s, 0));
	assert(first && !strcmp(first, "http://a"));

	assert(clipboard_store_add_text(s, "https:// then http://valid.example"));
	g_autofree char *valid = clipboard_entry_first_url(clipboard_store_get(s, 0));
	assert(valid && !strcmp(valid, "http://valid.example"));

	assert(clipboard_store_add_text(s, "  example.com/path  "));
	g_autofree char *u2 = clipboard_entry_first_url(clipboard_store_get(s, 0));
	assert(u2 && strcmp(u2, "https://example.com/path") == 0);

	assert(clipboard_store_add_text(s, "plain   multiline\n\ttext"));
	g_autofree char *p3 = clipboard_entry_preview(clipboard_store_get(s, 0));
	assert(strcmp(p3, "plain multiline text") == 0);
	assert(clipboard_entry_matches(clipboard_store_get(s, 0), "multiline"));

	clipboard_store_free(s);
	g_autofree char *cmd = g_strdup_printf("rm -rf '%s'", dir);
	(void)system(cmd);
}

static void test_files_entries_and_symlinks(void)
{
	g_autofree char *dir = g_dir_make_tmp("tam-clip-files.XXXXXX", NULL);
	assert(dir != NULL);

	g_autofree char *real_file = g_build_filename(dir, "note.txt", NULL);
	assert(g_file_set_contents(real_file, "hi", 2, NULL));
	g_autofree char *link_path = g_build_filename(dir, "note-link", NULL);
	assert(symlink(real_file, link_path) == 0);
	g_autofree char *broken_link = g_build_filename(dir, "broken-link", NULL);
	assert(symlink("/nonexistent/tam-clip-target", broken_link) == 0);

	/* Parse x-special/gnome-copied-files (cut) with CRLF and comments. */
	enum clipboard_file_op op = CLIPBOARD_FILE_COPY;
	char **parsed = NULL;
	size_t pcount = 0;
	g_autofree char *uri1 = g_filename_to_uri(real_file, NULL, NULL);
	g_autofree char *uri2 = g_filename_to_uri(link_path, NULL, NULL);
	g_autofree char *gnome = g_strdup_printf("cut\r\n# comment\r\n%s\r\n%s\r\n", uri1, uri2);
	assert(clipboard_parse_files_payload(gnome, true, &op, &parsed, &pcount));
	assert(op == CLIPBOARD_FILE_CUT);
	assert(pcount == 2);
	assert(strcmp(parsed[0], real_file) == 0);
	assert(strcmp(parsed[1], link_path) == 0);
	g_strfreev(parsed);

	/* Reject invalid gnome header. */
	assert(!clipboard_parse_files_payload("bogus\nfile:///tmp/x\n", true, &op, &parsed, &pcount));

	/* Add copy then cut of same path: distinct ops so cut promotes cleanly. */
	struct clipboard_store *s = clipboard_store_new(dir, 10);
	const char *one_file[] = { real_file };
	assert(clipboard_store_add_files(s, CLIPBOARD_FILE_COPY, one_file, 1));
	assert(clipboard_store_add_files(s, CLIPBOARD_FILE_CUT, one_file, 1));
	assert(clipboard_store_count(s) == 2);
	assert(clipboard_store_get(s, 0)->file_op == CLIPBOARD_FILE_CUT);
	assert(!clipboard_store_add_files(s, CLIPBOARD_FILE_CUT, one_file, 1));

	/* Single symlink metadata & search. */
	const char *one_link[] = { broken_link };
	assert(clipboard_store_add_files(s, CLIPBOARD_FILE_COPY, one_link, 1));
	const struct clipboard_entry *le = clipboard_store_get(s, 0);
	assert(clipboard_entry_is_file_list(le));
	assert(clipboard_entry_is_single_symlink(le));
	g_autofree char *lp = clipboard_entry_preview(le);
	assert(strcmp(lp, "Copy · broken-link") == 0);
	g_autofree char *lf = clipboard_entry_full_text(le);
	assert(strstr(lf, "link  ") != NULL);
	assert(strstr(lf, "-> /nonexistent/tam-clip-target") != NULL);
	assert(strstr(lf, "(broken)") != NULL);
	assert(clipboard_entry_matches(le, "symlink"));
	assert(clipboard_entry_matches(le, "broken-link"));

	/* JSON round-trip preserves file op and paths. */
	assert(clipboard_store_save(s));
	clipboard_store_free(s);
	s = clipboard_store_new(dir, 10);
	assert(clipboard_store_load(s));
	assert(clipboard_store_count(s) == 3);
	assert(clipboard_store_get(s, 0)->kind == CLIPBOARD_FILES);
	assert(clipboard_store_get(s, 1)->file_op == CLIPBOARD_FILE_CUT);
	assert(clipboard_store_get(s, 2)->file_op == CLIPBOARD_FILE_COPY);

	/* Mark cut path done removes only the cut entry. */
	assert(clipboard_store_remove_cut_paths(s, one_file, 1));
	assert(clipboard_store_count(s) == 2);
	assert(clipboard_store_get(s, 0)->kind == CLIPBOARD_FILES);
	assert(clipboard_store_get(s, 1)->file_op == CLIPBOARD_FILE_COPY);

	clipboard_store_free(s);
	g_autofree char *cmd = g_strdup_printf("rm -rf '%s'", dir);
	(void)system(cmd);
}

int main(void)
{
	test_text_dedup_cap_and_persistence();
	test_images_and_orphan_cleanup();
	test_formatting_and_urls();
	test_files_entries_and_symlinks();
	puts("clipboard-history: ok");
	return 0;
}
