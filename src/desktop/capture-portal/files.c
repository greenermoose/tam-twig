// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include <atom/atom.h>
#include <fnmatch.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static atom_widget *list, *entry, *location, *status, *filter;
static GPtrArray *names;
static GHashTable *marked;
static char *folder, *overwrite;
static char **patterns;
static bool save, directory, multiple, filtered;

static void cancel(atom_widget *w, void *data) {
  (void)w;
  (void)data;
  atom_quit(1);
}
static bool matches(const char *name) {
  if (!filtered)
    return true;
  for (char **p = patterns; *p; ++p) {
    if (**p == '0' && !fnmatch(*p + 1, name, FNM_CASEFOLD))
      return true;
    if (**p == '1') {
      g_autofree char *type = g_content_type_guess(name, NULL, 0, NULL);
      if (type && !fnmatch(*p + 1, type, 0))
        return true;
    }
  }
  return false;
}
static int compare(const void *a, const void *b) {
  return g_utf8_collate(*(char *const *)a, *(char *const *)b);
}
static void load_folder(const char *path) {
  g_autofree char *next = g_canonicalize_filename(path, folder);
  GDir *dir = g_dir_open(next, 0, NULL);
  if (!dir) {
    atom_label_text_set(status, "Cannot read directory");
    return;
  }
  g_free(folder);
  folder = g_steal_pointer(&next);
  g_clear_pointer(&overwrite, g_free);
  g_ptr_array_set_size(names, 0);
  g_hash_table_remove_all(marked);
  const char *name;
  while ((name = g_dir_read_name(dir))) {
    if (!g_utf8_validate(name, -1, NULL))
      continue;
    g_autofree char *file = g_build_filename(folder, name, NULL);
    if (g_file_test(file, G_FILE_TEST_IS_DIR))
      g_ptr_array_add(names, g_strconcat(name, "/", NULL));
    else if (!directory && matches(name))
      g_ptr_array_add(names, g_strdup(name));
  }
  g_dir_close(dir);
  g_ptr_array_sort(names, compare);
  atom_label_text_set(location, folder);
  atom_label_text_set(status, multiple ? "Select files, then choose Open" : "");
  atom_list_count_set(list, 0);
  atom_list_count_set(list, names->len);
  if (!save)
    atom_entry_text_set(entry, "");
}
static void up(atom_widget *w, void *data) {
  (void)w;
  (void)data;
  load_folder("..");
}
static void toggle(atom_widget *w, void *data) {
  (void)w;
  (void)data;
  filtered = !filtered;
  atom_button_text_set(filter,
                       filtered ? "Show all files" : "Use requested filters");
  load_folder(folder);
}
static void build(atom_widget *row, void *data) {
  (void)data;
  atom_data_set(row, atom_label_add(row, ""));
}
static void fill(atom_widget *row, size_t i, void *data) {
  (void)data;
  const char *name = names->pdata[i];
  g_autofree char *text =
      g_strconcat(g_hash_table_contains(marked, name) ? "✓  " : "", name, NULL);
  atom_label_text_set(atom_data_get(row), text);
}
static void select_row(atom_widget *w, void *data) {
  (void)data;
  size_t i = atom_list_selected_get(w);
  if (i >= names->len)
    return;
  char *name = names->pdata[i];
  if (g_str_has_suffix(name, "/")) {
    load_folder(name);
    return;
  }
  if (!multiple) {
    atom_entry_text_set(entry, name);
    return;
  }
  if (!g_hash_table_remove(marked, name))
    g_hash_table_add(marked, name);
  g_autofree char *count =
      g_strdup_printf("%u selected", g_hash_table_size(marked));
  atom_label_text_set(status, count);
  atom_list_count_set(list, names->len);
}
static void accept(atom_widget *w, void *data) {
  (void)w;
  (void)data;
  const char *name = atom_entry_text_get(entry);
  g_autoptr(GString) output = g_string_new(NULL);
  if (multiple && g_hash_table_size(marked)) {
    for (size_t i = 0; i < names->len; i++) {
      if (!g_hash_table_contains(marked, names->pdata[i]))
        continue;
      g_autofree char *path = g_build_filename(folder, names->pdata[i], NULL);
      if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
        goto invalid;
      g_string_append_len(output, path, strlen(path) + 1);
    }
  } else {
    if (!*name && !directory)
      goto invalid;
    g_autofree char *path = g_canonicalize_filename(*name ? name : ".", folder);
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
      if (!directory) {
        load_folder(path);
        atom_entry_text_set(entry, "");
        return;
      }
    } else if (directory ||
               (!save && !g_file_test(path, G_FILE_TEST_IS_REGULAR)))
      goto invalid;
    else if (save) {
      g_autofree char *parent = g_path_get_dirname(path);
      if (access(parent, W_OK | X_OK))
        goto invalid;
      struct stat st;
      if (lstat(path, &st) == 0) {
        if (!S_ISREG(st.st_mode))
          goto invalid;
        if (g_strcmp0(overwrite, path)) {
          g_free(overwrite);
          overwrite = g_strdup(path);
          atom_label_text_set(status,
                              "File exists. Choose Save again to replace it.");
          return;
        }
      } else if (errno != ENOENT)
        goto invalid;
    }
    g_string_append_len(output, path, strlen(path) + 1);
  }
  if (output->len > 4096) {
    atom_label_text_set(status, "Selection too large");
    return;
  }
  atom_quit(write(1, output->str, output->len) == (ssize_t)output->len ? 0 : 2);
  return;
invalid:
  atom_label_text_set(status, "Choose a valid file or directory");
}
static void show_guide(void *data)
{
  static const tam_tui_action_t rows[] = {
    {"move", "Move through the list", {"Up", "Down"}, 0},
    {"use", "Choose or use the control", {"Enter"}, 0},
    {"next", "Next or previous control", {"Tab", "Shift+Tab"}, 0},
    {"cancel", "Cancel", {"Escape"}, 0},
  };
  atom_guide_open(data, &(tam_guide_t){
    .program = "tam-dock",
    .context = "Choosing a file",
    .intro = "An app asked for a file. Choose it here, or cancel.",
    .extra = rows, .count = sizeof rows / sizeof rows[0], .self_contained = true });
}

int main(int argc, char **argv) {
  if (argc < 7 || getenv("WAYLAND_SOCKET") || atom_init())
    return 2;
  save = !strcmp(argv[1], "SaveFile");
  directory = atoi(argv[2]);
  multiple = atoi(argv[3]) && !directory && !save;
  patterns = argv + 7;
  filtered = *patterns != NULL;
  names = g_ptr_array_new_with_free_func(g_free);
  marked = g_hash_table_new(g_str_hash, g_str_equal);
  atom_widget *win = atom_win_add(save ? "Save file" : "Open",
                                  "org.tamlinux.file-picker", 660, 520);
  if (!win)
    return 2;
  atom_widget *box = atom_box_add(win, ATOM_VERTICAL);
  atom_box_padding_set(box, 12);
  atom_label_add(box, argv[6]);
  location = atom_label_add(box, "");
  list = atom_list_add(box, 28, build, fill, NULL);
  atom_expand(list, 1, 1);
  atom_on(list, ATOM_SELECTED, select_row, NULL);
  entry = atom_entry_add(box);
  atom_entry_placeholder_set(entry, directory ? "Current directory"
                                              : "File name or path");
  atom_on(entry, ATOM_ACTIVATED, accept, NULL);
  status = atom_label_add(box, "");
  atom_widget *buttons = atom_box_add(box, ATOM_HORIZONTAL);
  atom_on(atom_button_add(buttons, "Up"), ATOM_CLICKED, up, NULL);
  if (filtered) {
    filter = atom_button_add(buttons, "Show all files");
    atom_on(filter, ATOM_CLICKED, toggle, NULL);
  }
  atom_on(atom_button_add(buttons, "Cancel"), ATOM_CLICKED, cancel, NULL);
  atom_on(atom_button_add(buttons, save        ? "Save"
                                   : directory ? "Choose folder"
                                               : "Open"),
          ATOM_CLICKED, accept, NULL);
  atom_on(win, ATOM_CLOSE, cancel, NULL);
  atom_win_key(win, 0, ATOM_KEY_ESC, cancel, NULL);
  atom_guide_bind(win, show_guide, win);
  load_folder(argv[4][0] == '/' ? argv[4] : g_get_home_dir());
  if (!folder)
    load_folder(g_get_home_dir());
  if (!folder)
    return 2;
  if (save && !strchr(argv[5], '/'))
    atom_entry_text_set(entry, argv[5]);
  int result = atom_run();
  atom_shutdown();
  g_hash_table_unref(marked);
  g_ptr_array_unref(names);
  g_free(folder);
  g_free(overwrite);
  return result;
}
