/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _XOPEN_SOURCE 700
#include "go-private.h"
#include "quicklaunch-panel.h"

#include <gio/gdesktopappinfo.h>
#include <stdlib.h>
#include <tam.h>

enum view { SHORTCUTS, PICK_APP, PICK_PROGRAM };
enum edit_mode { EDIT_PROGRAM, EDIT_LEGACY_ACTION, EDIT_LEGACY_TARGET, EDIT_LEGACY_DESKTOP };
enum focus_kind { QL_FOCUS_NONE, QL_FOCUS_FOLLOW, QL_FOCUS_UP, QL_FOCUS_DOWN, QL_FOCUS_EDIT, QL_FOCUS_DEL };

struct ql_row {
	char *id;
	atom_widget *up, *down, *edit, *del;
};

struct quicklaunch_panel {
	atom_widget *root, *page, *follow_btn, *add_btn, *list_error;
	atom_widget *filter, *results, *choose, *empty_results;
	atom_widget *modal_body, *modal_error;
	atom_widget *name_entry, *program_entry, *flags_entry, *env_view, *workspace_entry;
	atom_widget *program_note;
	atom_widget *destination_entry, *visibility_btn, *visibility_note;
	GPtrArray *matches, *programs, *rows;
	void (*done)(void);
	enum view view;
	enum edit_mode mode;
	unsigned revision;
	enum view pending_picker;
	bool reopen_modal_on_cancel, saved_refresh;
	char *focus_id;
	enum focus_kind focus_kind;
	/* Draft persisted across app-picker round-trips. */
	char *id, *name, *program, *flags, *env, *workspace, *destination;
	enum menu_hidden_edit hidden_edit;
};

static struct quicklaunch_panel *panel;

static void show_shortcuts(void);
static void show_picker(enum view kind);
static void open_modal(void);

static void ql_row_free(void *data)
{
	struct ql_row *r = data;
	g_free(r->id);
	g_free(r);
}

static void clear_draft(void)
{
	g_clear_pointer(&panel->id, g_free);
	g_clear_pointer(&panel->name, g_free);
	g_clear_pointer(&panel->program, g_free);
	g_clear_pointer(&panel->flags, g_free);
	g_clear_pointer(&panel->env, g_free);
	g_clear_pointer(&panel->workspace, g_free);
	g_clear_pointer(&panel->destination, g_free);
	panel->mode = EDIT_PROGRAM;
	panel->hidden_edit = MENU_HIDDEN_KEEP;
	panel->pending_picker = SHORTCUTS;
	panel->reopen_modal_on_cancel = false;
}

static void clear_modal_refs(void)
{
	panel->modal_body = NULL;
	panel->modal_error = NULL;
	panel->name_entry = NULL;
	panel->program_entry = NULL;
	panel->program_note = NULL;
	panel->flags_entry = NULL;
	panel->env_view = NULL;
	panel->workspace_entry = NULL;
	panel->destination_entry = NULL;
	panel->visibility_btn = NULL;
	panel->visibility_note = NULL;
}

static void destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	clear_draft();
	clear_modal_refs();
	g_clear_pointer(&panel->focus_id, g_free);
	g_ptr_array_unref(panel->rows);
	g_ptr_array_unref(panel->matches);
	g_ptr_array_unref(panel->programs);
	g_clear_pointer(&panel, g_free);
}

static atom_widget *box(atom_widget *parent, enum atom_orient direction, int spacing)
{
	atom_widget *w = atom_box_add(parent, direction);
	atom_box_padding_set(w, 0);
	atom_box_spacing_set(w, spacing);
	return w;
}

static atom_widget *button(atom_widget *parent, const char *label, const char *style,
	atom_cb click, void *data)
{
	atom_widget *w = atom_button_add(parent, label);
	atom_style(w, style);
	atom_on(w, ATOM_CLICKED, click, data);
	return w;
}

static atom_widget *page(enum view view)
{
	atom_del(panel->page);
	g_ptr_array_set_size(panel->rows, 0);
	panel->follow_btn = panel->add_btn = panel->list_error = NULL;
	panel->filter = panel->results = panel->choose = panel->empty_results = NULL;
	panel->view = view;
	panel->page = box(panel->root, ATOM_VERTICAL, 8);
	atom_expand(panel->page, 1, 1);
	return panel->page;
}

static void done(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	panel->done();
}

static void show_list_error(const char *error)
{
	if (!panel->list_error)
		return;
	atom_label_text_set(panel->list_error, error);
	atom_visible_set(panel->list_error, error && *error);
}

static void show_modal_error(const char *error)
{
	if (!panel->modal_error)
		return;
	atom_label_text_set(panel->modal_error, error);
	atom_visible_set(panel->modal_error, error && *error);
}

static char *join_flags_quoted(char *const *argv, size_t start)
{
	GString *out = g_string_new(NULL);
	for (size_t i = start; argv && argv[i]; i++) {
		if (out->len)
			g_string_append_c(out, ' ');
		const char *arg = argv[i];
		bool plain = *arg != '\0';
		for (const unsigned char *p = (const unsigned char *)arg; *p && plain; p++)
			if (!g_ascii_isalnum(*p) && !strchr("-_./=:+@,", *p))
				plain = false;
		if (plain) {
			g_string_append(out, arg);
		} else {
			g_autofree char *q = g_shell_quote(arg);
			g_string_append(out, q);
		}
	}
	return g_string_free(out, FALSE);
}

static char *resolve_program_path(const char *cmd)
{
	if (!cmd || !*cmd)
		return g_strdup("");
	if (strchr(cmd, '/'))
		return g_strdup(cmd);
	char *found = tam_command(cmd);
	if (found) {
		char *copy = g_strdup(found);
		free(found);
		return copy;
	}
	return g_strdup(cmd);
}

static bool executable_program(const char *path)
{
	return menu_valid_program(path) && g_file_test(path, G_FILE_TEST_IS_REGULAR) &&
		g_file_test(path, G_FILE_TEST_IS_EXECUTABLE);
}

static const char *check_program(const char *input, char **path_out)
{
	if (!*input)
		return "Enter a program name or use Find Program.";
	if (strchr(input, '/') && !g_path_is_absolute(input))
		return "Enter a program name or an absolute path starting with /.";
	g_autofree char *path = resolve_program_path(input);
	if (!g_path_is_absolute(path))
		return "Program name not found. Use Find Program or enter its full path.";
	if (!menu_valid_program(path))
		return "Enter a valid program path. Put any arguments in Flags.";
	if (!g_file_test(path, G_FILE_TEST_EXISTS))
		return "Path not found. Use Find Program to look for it by name.";
	if (!executable_program(path))
		return "Choose an executable file. Put any arguments in Flags.";
	*path_out = g_steal_pointer(&path);
	return NULL;
}

static void program_changed(atom_widget *entry, void *data)
{
	(void)data;
	g_autofree char *input = g_strstrip(g_strdup(atom_entry_text_get(entry)));
	g_autofree char *path = NULL;
	const char *error = check_program(input, &path);
	g_autofree char *alternative = NULL;
	if (error && g_path_is_absolute(input)) {
		g_autofree char *name = g_path_get_basename(input);
		alternative = resolve_program_path(name);
	}
	g_autofree char *suggestion = alternative && executable_program(alternative) ?
		g_strdup_printf("Path can’t be launched. Found %s. Choose it with Find Program.", alternative) : NULL;
	const char *note = suggestion ? suggestion : error;
	if (path && strcmp(input, path))
		note = path;
	atom_label_text_set(panel->program_note, note ? note : "");
	atom_visible_set(panel->program_note, note != NULL);
	show_modal_error(NULL);
}

static bool has_shell_meta(const char *text)
{
	return strpbrk(text, "|&;<>()$`*?[]#~") != NULL;
}

static bool parse_tam_app_action(const char *action, char **program_out, char **flags_out)
{
	static const char prefix[] = "tam-app -- ";
	if (!action || !g_str_has_prefix(action, prefix))
		return false;
	const char *rest = action + sizeof(prefix) - 1;
	while (*rest == ' ')
		rest++;
	if (!*rest || has_shell_meta(rest))
		return false;
	g_auto(GStrv) argv = NULL;
	int argc = 0;
	if (!g_shell_parse_argv(rest, &argc, &argv, NULL) || argc < 1 || !argv[0])
		return false;
	*program_out = resolve_program_path(argv[0]);
	*flags_out = join_flags_quoted(argv, 1);
	return true;
}

static char *strip_desktop_field_codes(const char *word, const char *name)
{
	GString *out = g_string_new(NULL);
	bool saw_code = false;
	for (const char *p = word; *p; p++) {
		if (*p != '%' || !p[1]) {
			g_string_append_c(out, *p);
			continue;
		}
		p++;
		if (*p == '%')
			g_string_append_c(out, '%');
		else {
			saw_code = true;
			if (*p == 'c' && name)
				g_string_append(out, name);
		}
	}
	bool empty = saw_code && !out->len;
	char *res = g_string_free(out, FALSE);
	if (empty)
		g_clear_pointer(&res, g_free);
	return res;
}

static bool load_desktop_command(const char *desktop_id, char **label_out,
	char **program_out, char **flags_out)
{
	g_autoptr(GDesktopAppInfo) info = g_desktop_app_info_new(desktop_id);
	if (!info)
		return false;
	const char *exec = g_app_info_get_commandline(G_APP_INFO(info));
	if (!exec)
		return false;
	g_auto(GStrv) raw = NULL;
	if (!g_shell_parse_argv(exec, NULL, &raw, NULL) || !raw)
		return false;
	g_autoptr(GPtrArray) clean = g_ptr_array_new_with_free_func(g_free);
	const char *app_name = g_app_info_get_name(G_APP_INFO(info));
	for (size_t i = 0; raw[i]; i++) {
		char *w = strip_desktop_field_codes(raw[i], app_name);
		if (w)
			g_ptr_array_add(clean, w);
	}
	if (!clean->len)
		return false;
	g_ptr_array_add(clean, NULL);
	if (label_out)
		*label_out = g_strdup(g_app_info_get_display_name(G_APP_INFO(info)));
	*program_out = resolve_program_path(clean->pdata[0]);
	*flags_out = join_flags_quoted((char *const *)clean->pdata, 1);
	return true;
}

static char *format_flags_json(tam_jtree *row)
{
	tam_jtree *flags = go_member(row, "flags");
	if (!tam_jtree_is_type(flags, TAM_JTREE_ARRAY))
		return g_strdup("");
	size_t n = tam_jtree_array_length(flags);
	g_autofree char **argv = g_new0(char *, n + 1);
	for (size_t i = 0; i < n; i++) {
		tam_jtree *v = tam_jtree_array_get_idx(flags, i);
		argv[i] = g_strdup(tam_jtree_is_type(v, TAM_JTREE_STRING) ? tam_jtree_get_string(v) : "");
	}
	char *out = join_flags_quoted(argv, 0);
	for (size_t i = 0; i < n; i++)
		g_free(argv[i]);
	return out;
}

static char *format_env_json(tam_jtree *row)
{
	tam_jtree *env = go_member(row, "env");
	if (!tam_jtree_is_type(env, TAM_JTREE_OBJECT))
		return g_strdup("");
	GString *out = g_string_new(NULL);
	tam_jtree_object_foreach(env, k, v) {
		if (!tam_jtree_is_type(v, TAM_JTREE_STRING))
			continue;
		if (out->len)
			g_string_append_c(out, '\n');
		g_string_append_printf(out, "%s=%s", k, tam_jtree_get_string(v));
	}
	return g_string_free(out, FALSE);
}

static char *format_workspace_json(tam_jtree *row)
{
	tam_jtree *ws = go_member(row, "workspace");
	if (!tam_jtree_is_type(ws, TAM_JTREE_INT))
		return g_strdup("");
	int64_t val = tam_jtree_get_int64(ws);
	return (val >= 1 && val <= 9) ? g_strdup_printf("%" G_GINT64_FORMAT, val) : g_strdup("");
}

static void capture_modal_draft(void)
{
	if (!panel->modal_body)
		return;
	if (panel->name_entry) {
		g_free(panel->name);
		panel->name = g_strdup(atom_entry_text_get(panel->name_entry));
	}
	if (panel->program_entry) {
		g_free(panel->program);
		panel->program = g_strdup(atom_entry_text_get(panel->program_entry));
	}
	if (panel->flags_entry) {
		g_free(panel->flags);
		panel->flags = g_strdup(atom_entry_text_get(panel->flags_entry));
	}
	if (panel->env_view) {
		g_free(panel->env);
		panel->env = g_strdup(atom_entry_text_get(panel->env_view));
	}
	if (panel->workspace_entry) {
		g_free(panel->workspace);
		panel->workspace = g_strdup(atom_entry_text_get(panel->workspace_entry));
	}
	if (panel->destination_entry) {
		g_free(panel->destination);
		panel->destination = g_strdup(atom_entry_text_get(panel->destination_entry));
	}
}

static void set_focus_target(const char *id, enum focus_kind kind)
{
	g_free(panel->focus_id);
	panel->focus_id = g_strdup(id);
	panel->focus_kind = kind;
}

static bool follow_workspace_enabled(void)
{
	tam_jtree *fw = go_member(go_member(go_catalog_rows(), "quicklaunch"), "followWorkspace");
	return tam_jtree_is_type(fw, TAM_JTREE_BOOL) ? tam_jtree_get_boolean(fw) : true;
}

static void toggle_follow_workspace(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	if (!go_host.set_follow_workspace)
		return;
	bool next = !follow_workspace_enabled();
	const char *err = go_host.set_follow_workspace(panel->revision, next);
	if (err) {
		show_list_error(err);
		return;
	}
	panel->revision = go_host.catalog_revision();
	set_focus_target(NULL, QL_FOCUS_FOLLOW);
	show_shortcuts();
}

static void move_item(const char *id, int delta, enum focus_kind kind)
{
	if (!go_host.move_shortcut || !id)
		return;
	const char *err = go_host.move_shortcut(panel->revision, id, delta);
	if (err) {
		show_list_error(err);
		return;
	}
	panel->revision = go_host.catalog_revision();
	set_focus_target(id, kind);
	show_shortcuts();
}

static void move_up_clicked(atom_widget *widget, void *data)
{
	(void)data;
	move_item(atom_data_get(widget), -1, QL_FOCUS_UP);
}

static void move_down_clicked(atom_widget *widget, void *data)
{
	(void)data;
	move_item(atom_data_get(widget), 1, QL_FOCUS_DOWN);
}

static void load_item_into_draft(const char *id)
{
	tam_jtree *row = go_member(go_catalog_rows(), id);
	if (!row)
		return;
	clear_draft();
	panel->revision = go_host.catalog_revision();
	panel->id = g_strdup(id);
	panel->name = g_strdup(go_jstr(row, "label"));
	tam_jtree *hidden = go_member(row, "hidden");
	if (tam_jtree_is_type(hidden, TAM_JTREE_BOOL))
		panel->hidden_edit = tam_jtree_get_boolean(hidden) ? MENU_HIDDEN_HIDE : MENU_HIDDEN_SHOW;
	else if (menu_quicklaunch_power_copy(id))
		panel->hidden_edit = MENU_HIDDEN_HIDE;
	else
		panel->hidden_edit = MENU_HIDDEN_KEEP;
	const char *program = go_jstr(row, "program");
	const char *action = go_jstr(row, "action");
	const char *desktop = go_jstr(row, "desktop");
	const char *target = go_jstr(row, "target");
	if (*program) {
		panel->mode = EDIT_PROGRAM;
		panel->program = g_strdup(program);
		panel->flags = format_flags_json(row);
		panel->env = format_env_json(row);
		panel->workspace = format_workspace_json(row);
	} else if (*action) {
		char *parsed_prog = NULL, *parsed_flags = NULL;
		if (parse_tam_app_action(action, &parsed_prog, &parsed_flags)) {
			panel->mode = EDIT_PROGRAM;
			panel->program = parsed_prog;
			panel->flags = parsed_flags;
			panel->env = g_strdup("");
			panel->workspace = g_strdup("");
		} else {
			panel->mode = EDIT_LEGACY_ACTION;
			panel->destination = g_strdup(action);
		}
	} else if (*desktop) {
		panel->mode = EDIT_LEGACY_DESKTOP;
		panel->destination = g_strdup(desktop);
	} else if (*target) {
		panel->mode = EDIT_LEGACY_TARGET;
		panel->destination = g_strdup(target);
	} else {
		panel->mode = EDIT_PROGRAM;
	}
}

static void add_clicked(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	clear_draft();
	panel->revision = go_host.catalog_revision();
	panel->mode = EDIT_PROGRAM;
	set_focus_target(NULL, QL_FOCUS_NONE);
	open_modal();
}

static void edit_clicked(atom_widget *widget, void *data)
{
	(void)data;
	const char *id = atom_data_get(widget);
	if (!go_member(go_catalog_rows(), id)) {
		show_shortcuts();
		return;
	}
	load_item_into_draft(id);
	set_focus_target(id, QL_FOCUS_EDIT);
	open_modal();
}

static char *pending_delete_id;

static void remove_answer(atom_widget *owner, bool accepted, void *data)
{
	(void)owner;
	(void)data;
	g_autofree char *id = g_steal_pointer(&pending_delete_id);
	if (!accepted || !id)
		return;
	struct menu_shortcut_edit edit = { .id = id };
	const char *error = go_host.save_shortcut(panel->revision, &edit);
	if (error) {
		show_list_error(error);
		return;
	}
	panel->revision = go_host.catalog_revision();
	set_focus_target(NULL, QL_FOCUS_NONE);
	show_shortcuts();
}

static void delete_clicked(atom_widget *widget, void *data)
{
	(void)data;
	const char *id = atom_data_get(widget);
	tam_jtree *row = go_member(go_catalog_rows(), id);
	if (!row) {
		show_shortcuts();
		return;
	}
	g_free(pending_delete_id);
	pending_delete_id = g_strdup(id);
	const char *name = go_jstr(row, "label");
	g_autofree char *message = g_strdup_printf("Remove “%s” and any items inside it?", name);
	if (atom_confirm(widget, "Remove Quick Launch item", message, "Remove", remove_answer, NULL) < 0) {
		g_clear_pointer(&pending_delete_id, g_free);
		show_list_error("Could not open the removal confirmation.");
	}
}

static void free_item_id(atom_widget *widget, void *data)
{
	(void)data;
	g_free(atom_data_get(widget));
}

static atom_widget *row_button(atom_widget *parent, const char *label, const char *style,
	int min_w, const char *tooltip, atom_cb cb, const char *id)
{
	atom_widget *b = button(parent, label, style, cb, NULL);
	atom_min_size(b, min_w, 0);
	atom_data_set(b, g_strdup(id));
	atom_on(b, ATOM_DESTROY, free_item_id, NULL);
	if (tooltip)
		atom_tooltip_set(b, tooltip);
	return b;
}

static bool has_sibling(GPtrArray *ids, GPtrArray *parents, size_t at, int dir)
{
	const char *parent = g_ptr_array_index(parents, at);
	if (dir < 0) {
		for (size_t i = at; i-- > 0;)
			if (strcmp(g_ptr_array_index(parents, i), parent) == 0)
				return true;
		return false;
	}
	for (size_t i = at + 1; i < ids->len; i++)
		if (strcmp(g_ptr_array_index(parents, i), parent) == 0)
			return true;
	return false;
}

static void apply_pending_focus(void)
{
	atom_widget *target = NULL;
	if (panel->focus_kind == QL_FOCUS_FOLLOW && panel->follow_btn) {
		target = panel->follow_btn;
	} else if (panel->focus_id) {
		for (size_t i = 0; i < panel->rows->len; i++) {
			struct ql_row *r = g_ptr_array_index(panel->rows, i);
			if (strcmp(r->id, panel->focus_id) != 0)
				continue;
			switch (panel->focus_kind) {
			case QL_FOCUS_UP:
				target = !atom_disabled_get(r->up) ? r->up :
					!atom_disabled_get(r->down) ? r->down : r->edit;
				break;
			case QL_FOCUS_DOWN:
				target = !atom_disabled_get(r->down) ? r->down :
					!atom_disabled_get(r->up) ? r->up : r->edit;
				break;
			case QL_FOCUS_DEL:
				target = r->del;
				break;
			default:
				target = r->edit;
				break;
			}
			break;
		}
	}
	if (!target)
		target = panel->add_btn;
	if (target)
		atom_focus(target);
}

static void show_shortcuts(void)
{
	panel->revision = go_host.catalog_revision();
	atom_widget *view = page(SHORTCUTS);

	atom_widget *header = box(view, ATOM_HORIZONTAL, 6);
	atom_widget *heading = atom_label_add(header, "Manage Quick Launch");
	atom_style(heading, "heading");
	atom_expand(heading, 1, 0);
	atom_align(heading, ATOM_START, ATOM_CENTER);
	panel->add_btn = button(header, "Add Item", "accent", add_clicked, NULL);
	button(header, "Done", "flat", done, NULL);

	atom_widget *opts = box(view, ATOM_HORIZONTAL, 8);
	atom_widget *opt_lbl = atom_label_add(opts, "Switch to workspace on launch");
	atom_style(opt_lbl, "muted");
	atom_expand(opt_lbl, 1, 0);
	atom_align(opt_lbl, ATOM_START, ATOM_CENTER);
	panel->follow_btn = button(opts, follow_workspace_enabled() ? "On" : "Off", "flat",
		toggle_follow_workspace, NULL);
	atom_min_size(panel->follow_btn, 48, 0);
	atom_tooltip_set(panel->follow_btn,
		"When an item sets a workspace tag, switch to that workspace on launch.");

	panel->list_error = atom_label_add(view, "");
	atom_style(panel->list_error, "danger");
	atom_label_wrap_set(panel->list_error, true);
	atom_visible_set(panel->list_error, false);

	atom_separator_add(view);

	atom_widget *scroll = atom_scroller_add(view);
	atom_expand(scroll, 1, 1);
	atom_widget *list = box(scroll, ATOM_VERTICAL, 4);
	atom_expand(list, 1, 0);
	atom_align(list, ATOM_FILL, ATOM_START);

	g_autoptr(GPtrArray) ids = g_ptr_array_new();
	g_autoptr(GPtrArray) parents = g_ptr_array_new();
	tam_jtree *catalog = go_catalog_rows();
	tam_jtree_object_foreach(catalog, id, row) {
		(void)row;
		if (!menu_descendant(catalog, id, "quicklaunch"))
			continue;
		g_ptr_array_add(ids, (void *)id);
		g_ptr_array_add(parents, (void *)go_jstr(row, "parent"));
	}

	atom_widget *group = NULL;
	for (size_t i = 0; i < ids->len; i++) {
		/* Keep the list usable past Atom's per-box child limit. */
		if (i % 128 == 0)
			group = box(list, ATOM_VERTICAL, 4);
		const char *id = g_ptr_array_index(ids, i);
		tam_jtree *row = go_member(catalog, id);
		const char *name = go_jstr(row, "label");
		const char *parent = g_ptr_array_index(parents, i);
		bool shown = go_quicklaunch_shown(id);
		g_autofree char *reason = shown ? NULL : go_quicklaunch_hidden_reason(id);
		g_autofree char *path = strcmp(parent, "quicklaunch") ? go_path(id) : NULL;
		g_autofree char *label = g_strconcat(path ? path : "", path ? " › " : "", name, NULL);

		atom_widget *line = box(group, ATOM_HORIZONTAL, 4);
		atom_min_size(line, 0, GO_ROW_H);

		atom_widget *info = box(line, ATOM_HORIZONTAL, 6);
		atom_expand(info, 1, 0);
		atom_widget *lbl = atom_label_add(info, label);
		atom_expand(lbl, 1, 0);
		atom_align(lbl, ATOM_START, ATOM_CENTER);
		if (!shown)
			atom_style(lbl, "muted");
		if (!shown) {
			atom_widget *pill = atom_label_add(info, "Hidden");
			atom_style(pill, "pill");
			atom_align(pill, ATOM_END, ATOM_CENTER);
			if (reason)
				atom_tooltip_set(pill, reason);
		}

		tam_jtree *ws = go_member(row, "workspace");
		if (tam_jtree_is_type(ws, TAM_JTREE_INT)) {
			int64_t tag = tam_jtree_get_int64(ws);
			if (tag >= 1 && tag <= 9) {
				g_autofree char *ws_text = g_strdup_printf("[%" G_GINT64_FORMAT "]", tag);
				atom_widget *badge = atom_label_add(info, ws_text);
				atom_style(badge, "muted");
				atom_align(badge, ATOM_END, ATOM_CENTER);
			}
		}

		atom_widget *up = row_button(line, "↑", "flat", 28, "Move up (Alt+Up)",
			move_up_clicked, id);
		atom_widget *down = row_button(line, "↓", "flat", 28, "Move down (Alt+Down)",
			move_down_clicked, id);
		atom_widget *edit = row_button(line, "Edit", "flat", 44, "Edit item",
			edit_clicked, id);
		atom_widget *del = row_button(line, "Delete", "danger", 56, "Delete item",
			delete_clicked, id);
		atom_disabled_set(up, !has_sibling(ids, parents, i, -1));
		atom_disabled_set(down, !has_sibling(ids, parents, i, 1));

		struct ql_row *rec = g_new0(struct ql_row, 1);
		rec->id = g_strdup(id);
		rec->up = up;
		rec->down = down;
		rec->edit = edit;
		rec->del = del;
		g_ptr_array_add(panel->rows, rec);
	}
	if (!ids->len)
		atom_style(atom_label_add(list, "No shortcuts yet."), "muted");
	apply_pending_focus();
}

static void picker_row_build(atom_widget *row, void *data)
{
	(void)data;
	atom_widget *label = atom_label_add(row, "");
	atom_expand(label, 1, 0);
	atom_data_set(row, label);
}

static void picker_row_fill(atom_widget *row, size_t index, void *data)
{
	(void)data;
	if (panel->view == PICK_PROGRAM) {
		atom_label_text_set(atom_data_get(row), g_ptr_array_index(panel->matches, index));
		return;
	}
	const struct go_app *app = g_ptr_array_index(panel->matches, index);
	g_autofree char *label = app->twin ? g_strdup_printf("%s · %s", app->label, app->id) : NULL;
	atom_label_text_set(atom_data_get(row), label ? label : app->label);
}

static gint compare_programs(gconstpointer left, gconstpointer right)
{
	const char *a = *(const char *const *)left;
	const char *b = *(const char *const *)right;
	int order = g_ascii_strcasecmp(strrchr(a, '/') + 1, strrchr(b, '/') + 1);
	return order ? order : strcmp(a, b);
}

static void scan_programs(void)
{
	g_ptr_array_set_size(panel->programs, 0);
	g_autofree char *command_path = tam_command_path();
	g_autofree char *path = g_strjoin(":", "/usr/bin/tamlinux:/usr/bin",
		command_path ? command_path : "", g_getenv("PATH") ? g_getenv("PATH") : "", NULL);
	g_auto(GStrv) dirs = g_strsplit(path, ":", -1);
	g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, free, NULL);
	for (char **dir = dirs; *dir; dir++) {
		if (!g_path_is_absolute(*dir))
			continue;
		char *canonical = realpath(*dir, NULL);
		if (!canonical)
			continue;
		if (!g_hash_table_add(seen, canonical))
			continue;
		g_autoptr(GDir) listing = g_dir_open(*dir, 0, NULL);
		const char *name;
		while (listing && (name = g_dir_read_name(listing))) {
			g_autofree char *program = g_build_filename(*dir, name, NULL);
			if (executable_program(program))
				g_ptr_array_add(panel->programs, g_steal_pointer(&program));
		}
	}
	g_ptr_array_sort(panel->programs, compare_programs);
}

static void filter_picker(atom_widget *entry, void *data)
{
	(void)data;
	g_autofree char *query = g_utf8_casefold(atom_entry_text_get(entry), -1);
	g_strstrip(query);
	g_ptr_array_set_size(panel->matches, 0);
	size_t selected = 0;
	if (panel->view == PICK_PROGRAM) {
		g_autofree char *input = g_strstrip(g_strdup(atom_entry_text_get(entry)));
		g_autofree char *exact = resolve_program_path(input);
		for (size_t i = 0; i < panel->programs->len; i++) {
			const char *path = g_ptr_array_index(panel->programs, i);
			const char *text = strchr(query, '/') ? path : strrchr(path, '/') + 1;
			g_autofree char *folded = g_utf8_casefold(text, -1);
			if (strstr(folded, query)) {
				if (!strcmp(path, exact))
					selected = panel->matches->len;
				g_ptr_array_add(panel->matches, (void *)path);
			}
		}
	} else {
		for (size_t i = 0; go.apps && i < go.apps->len; i++) {
			const struct go_app *app = g_ptr_array_index(go.apps, i);
			g_autofree char *label = g_utf8_casefold(app->label, -1);
			g_autofree char *id = g_utf8_casefold(app->id, -1);
			if (menu_desktop_id(app->id) && (strstr(label, query) || strstr(id, query)))
				g_ptr_array_add(panel->matches, (void *)app);
		}
	}
	atom_list_count_set(panel->results, panel->matches->len);
	atom_list_selected_set(panel->results, selected);
	atom_disabled_set(panel->choose, panel->matches->len == 0);
	atom_visible_set(panel->empty_results, panel->matches->len == 0);
}

static void cancel_picker(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	bool reopen = panel->reopen_modal_on_cancel;
	panel->reopen_modal_on_cancel = false;
	show_shortcuts();
	if (reopen)
		open_modal();
}

static void finish_picker(void)
{
	panel->reopen_modal_on_cancel = false;
	show_shortcuts();
	open_modal();
}

static void choose_result(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	size_t at = atom_list_selected_get(panel->results);
	if (at >= panel->matches->len)
		return;
	if (panel->view == PICK_PROGRAM) {
		const char *path = g_ptr_array_index(panel->matches, at);
		g_free(panel->program);
		panel->program = g_strdup(path);
		if (!panel->name || !*panel->name) {
			g_free(panel->name);
			panel->name = g_path_get_basename(path);
		}
		finish_picker();
		return;
	}
	const struct go_app *app = g_ptr_array_index(panel->matches, at);
	if (panel->mode == EDIT_LEGACY_DESKTOP) {
		g_free(panel->destination);
		panel->destination = g_strdup(app->id);
	} else {
		char *prog = NULL, *flags = NULL;
		if (load_desktop_command(app->id, NULL, &prog, &flags)) {
			g_free(panel->program);
			g_free(panel->flags);
			panel->program = prog;
			panel->flags = flags;
			if (!panel->name || !*panel->name) {
				g_free(panel->name);
				panel->name = g_strdup(app->label);
			}
			panel->mode = EDIT_PROGRAM;
		} else {
			g_free(panel->destination);
			panel->destination = g_strdup(app->id);
			if (!panel->name || !*panel->name) {
				g_free(panel->name);
				panel->name = g_strdup(app->label);
			}
			panel->mode = EDIT_LEGACY_DESKTOP;
		}
	}
	finish_picker();
}

static void show_picker(enum view kind)
{
	atom_widget *view = page(kind);
	bool programs = kind == PICK_PROGRAM;
	const char *title = programs ? "Find a Program" :
		panel->mode == EDIT_LEGACY_DESKTOP ? "Change App" : "Choose Installed App";
	atom_style(atom_label_add(view, title), "heading");
	panel->filter = atom_entry_add(view);
	atom_style(panel->filter, "search");
	atom_entry_placeholder_set(panel->filter, programs ? "Search by program name or path" : "Find an installed app");
	if (programs) {
		scan_programs();
		if (panel->program && *panel->program) {
			g_autofree char *name = g_path_get_basename(panel->program);
			atom_entry_text_set(panel->filter, name);
		}
	}
	panel->empty_results = atom_label_add(view, programs ? "No matching executables." : "No matching apps.");
	atom_style(panel->empty_results, "muted");
	panel->results = atom_list_add(view, GO_ROW_H, picker_row_build, picker_row_fill, NULL);
	atom_expand(panel->results, 1, 1);
	atom_widget *tools = box(view, ATOM_HORIZONTAL, 6);
	panel->choose = button(tools, programs ? "Choose Program" : "Choose App", "accent", choose_result, NULL);
	button(tools, "Cancel", "flat", cancel_picker, NULL);
	atom_on(panel->filter, ATOM_CHANGED, filter_picker, NULL);
	atom_on(panel->filter, ATOM_ACTIVATED, choose_result, NULL);
	filter_picker(panel->filter, NULL);
	atom_focus(panel->filter);
}

static void modal_finished(atom_widget *owner, bool accepted, void *data)
{
	(void)owner;
	(void)data;
	clear_modal_refs();
	if (panel->pending_picker != SHORTCUTS) {
		enum view kind = panel->pending_picker;
		panel->pending_picker = SHORTCUTS;
		panel->reopen_modal_on_cancel = true;
		show_picker(kind);
		return;
	}
	bool refresh = accepted && panel->saved_refresh;
	panel->saved_refresh = false;
	if (refresh) {
		panel->revision = go_host.catalog_revision();
		show_shortcuts();
	}
}

static void cancel_modal(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	if (panel->modal_body)
		atom_dialog_close(panel->modal_body, false);
}

static void pick_from_modal(atom_widget *widget, void *data)
{
	(void)widget;
	capture_modal_draft();
	panel->pending_picker = GPOINTER_TO_INT(data);
	if (panel->modal_body)
		atom_dialog_close(panel->modal_body, false);
}

static void convert_desktop_to_program(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	capture_modal_draft();
	char *prog = NULL, *flags = NULL;
	if (panel->destination && load_desktop_command(panel->destination, NULL, &prog, &flags)) {
		g_free(panel->program);
		g_free(panel->flags);
		panel->program = prog;
		panel->flags = flags;
		if (!panel->env)
			panel->env = g_strdup("");
		if (!panel->workspace)
			panel->workspace = g_strdup("");
		panel->mode = EDIT_PROGRAM;
		panel->pending_picker = SHORTCUTS;
		if (panel->modal_body)
			atom_dialog_close(panel->modal_body, false);
		open_modal();
	} else {
		show_modal_error("Could not read Exec command from this desktop entry.");
	}
}

static const char *parse_workspace_text(const char *raw, unsigned *out)
{
	g_autofree char *s = g_strstrip(g_strdup(raw ? raw : ""));
	if (!*s) {
		*out = 0;
		return NULL;
	}
	char *end = NULL;
	unsigned long val = strtoul(s, &end, 10);
	if (end == s || *end != '\0' || val < 1 || val > 9)
		return "Enter a workspace tag from 1 to 9, or leave blank for the focused workspace.";
	*out = (unsigned)val;
	return NULL;
}

static const char *parse_env_text(const char *raw, GPtrArray *out)
{
	g_auto(GStrv) lines = g_strsplit(raw ? raw : "", "\n", -1);
	for (size_t i = 0; lines && lines[i]; i++) {
		g_autofree char *line = g_strstrip(g_strdup(lines[i]));
		if (!*line)
			continue;
		const char *eq = strchr(line, '=');
		if (!eq || !menu_valid_env_name(line, (size_t)(eq - line)))
			return "Environment variables must be KEY=VALUE, one per line.";
		g_ptr_array_add(out, g_strdup(line));
	}
	g_ptr_array_add(out, NULL);
	return NULL;
}

static void update_visibility_ui(void)
{
	if (!panel->visibility_btn || !panel->visibility_note)
		return;
	bool is_hidden = panel->hidden_edit == MENU_HIDDEN_HIDE;
	atom_button_text_set(panel->visibility_btn, is_hidden ? "Hidden" : "Shown");
	g_autofree char *note = NULL;
	bool power = panel->id && menu_quicklaunch_power_copy(panel->id);
	tam_jtree *row = panel->id ? go_member(go_catalog_rows(), panel->id) : NULL;
	bool guard_hidden = panel->id && !go_shown(panel->id);
	tam_jtree *saved_hidden = row ? go_member(row, "hidden") : NULL;
	bool saved_manual_hide = tam_jtree_is_type(saved_hidden, TAM_JTREE_BOOL) &&
		tam_jtree_get_boolean(saved_hidden);
	if (is_hidden) {
		if (power && !saved_manual_hide)
			note = g_strdup("Hidden automatically: duplicate of System menu item. Click to show.");
		else
			note = g_strdup("Hidden from the Quick Launch menu.");
	} else if (guard_hidden && !saved_manual_hide) {
		const char *when = row ? go_jstr(row, "when") : "";
		note = *when ?
			g_strdup_printf("Still hidden by rule: when check failed (%s).", when) :
			g_strdup("Still hidden by menu rule.");
	} else if (power) {
		note = g_strdup("Overrides the default System duplicate filter.");
	} else {
		note = g_strdup("Visible in the Quick Launch menu.");
	}
	atom_label_text_set(panel->visibility_note, note);
}

static void toggle_visibility(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	panel->hidden_edit = panel->hidden_edit == MENU_HIDDEN_HIDE ?
		MENU_HIDDEN_SHOW : MENU_HIDDEN_HIDE;
	update_visibility_ui();
}

static void save_modal(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	capture_modal_draft();
	const char *label = panel->name ? panel->name : "";
	const char *err = NULL;
	if (panel->mode == EDIT_PROGRAM) {
		g_autofree char *input = g_strstrip(g_strdup(panel->program ? panel->program : ""));
		g_autofree char *program = NULL;
		if (check_program(input, &program)) {
			program_changed(panel->program_entry, NULL);
			atom_focus(panel->program_entry);
			return;
		}
		g_auto(GStrv) flags = NULL;
		const char *flags_text = panel->flags ? panel->flags : "";
		if (flags_text[strspn(flags_text, " \t\r\n")] != '\0') {
			GError *gerr = NULL;
			if (!g_shell_parse_argv(flags_text, NULL, &flags, &gerr)) {
				show_modal_error(gerr ? gerr->message : "Could not parse flags.");
				g_clear_error(&gerr);
				return;
			}
		}
		g_autoptr(GPtrArray) env = g_ptr_array_new_with_free_func(g_free);
		err = parse_env_text(panel->env, env);
		if (err) {
			show_modal_error(err);
			return;
		}
		unsigned workspace = 0;
		err = parse_workspace_text(panel->workspace, &workspace);
		if (err) {
			show_modal_error(err);
			return;
		}
		struct menu_shortcut_edit edit = {
			.id = panel->id,
			.label = label,
			.field = "program",
			.destination = program,
			.flags = (const char *const *)flags,
			.env = (const char *const *)env->pdata,
			.workspace = workspace,
			.hidden = panel->hidden_edit,
		};
		err = go_host.save_shortcut(panel->revision, &edit);
	} else {
		const char *field_name = panel->mode == EDIT_LEGACY_ACTION ? "action" :
			panel->mode == EDIT_LEGACY_DESKTOP ? "desktop" : "target";
		struct menu_shortcut_edit edit = {
			.id = panel->id,
			.label = label,
			.field = field_name,
			.destination = panel->destination ? panel->destination : "",
			.hidden = panel->hidden_edit,
		};
		err = go_host.save_shortcut(panel->revision, &edit);
	}
	if (err) {
		show_modal_error(err);
		return;
	}
	panel->saved_refresh = true;
	atom_dialog_close(panel->modal_body, true);
}

static atom_widget *modal_entry(atom_widget *form, const char *label, const char *value,
	const char *placeholder)
{
	if (label)
		atom_style(atom_label_add(form, label), "muted");
	atom_widget *entry = atom_entry_add(form);
	atom_entry_text_set(entry, value ? value : "");
	if (placeholder)
		atom_entry_placeholder_set(entry, placeholder);
	atom_on(entry, ATOM_ACTIVATED, save_modal, NULL);
	return entry;
}

static void open_modal(void)
{
	atom_widget *body = atom_dialog_add(panel->root, 500, modal_finished, NULL);
	if (!body) {
		show_list_error("Could not open the editor modal.");
		return;
	}
	panel->modal_body = body;
	atom_box_spacing_set(body, 6);
	atom_style(atom_label_add(body, panel->id ? "Edit Quick Launch Item" : "New Quick Launch Item"),
		"heading");

	panel->name_entry = modal_entry(body, "Label", panel->name, "e.g. Browser");

	if (panel->mode == EDIT_PROGRAM) {
		atom_style(atom_label_add(body, "Program"), "muted");
		atom_widget *program_row = box(body, ATOM_HORIZONTAL, 6);
		panel->program_entry = modal_entry(program_row, NULL, panel->program, "Program name or full path");
		atom_expand(panel->program_entry, 1, 0);
		button(program_row, "Find Program…", "flat", pick_from_modal, GINT_TO_POINTER(PICK_PROGRAM));
		panel->program_note = atom_label_add(body, "");
		atom_style(panel->program_note, "small");
		atom_label_wrap_set(panel->program_note, true);
		atom_on(panel->program_entry, ATOM_CHANGED, program_changed, NULL);
		panel->flags_entry = modal_entry(body, "Flags", panel->flags,
			"e.g. --new-window");
		atom_style(atom_label_add(body, "Environment Variables"), "muted");
		panel->env_view = atom_text_view_add(body);
		atom_entry_text_set(panel->env_view, panel->env ? panel->env : "");
		atom_entry_placeholder_set(panel->env_view, "KEY=VALUE (one per line)");
		atom_min_size(panel->env_view, 0, 72);
		panel->workspace_entry = modal_entry(body, "Workspace Tag", panel->workspace,
			"e.g. 3");
		atom_widget *hint = atom_label_add(body,
			"1–9 to open on that workspace. Leave blank to open on the focused workspace.");
		atom_style(hint, "small");
		atom_label_wrap_set(hint, true);
	} else if (panel->mode == EDIT_LEGACY_DESKTOP) {
		const struct go_app *app = panel->destination ? go_app_by_id(panel->destination) : NULL;
		atom_style(atom_label_add(body, "App"), "muted");
		atom_label_add(body, app ? app->label : (panel->destination ? panel->destination : ""));
		atom_widget *row = box(body, ATOM_HORIZONTAL, 6);
		button(row, "Change App…", "flat", pick_from_modal, GINT_TO_POINTER(PICK_APP));
		button(row, "Convert to Program Path…", "flat", convert_desktop_to_program, NULL);
	} else {
		panel->destination_entry = modal_entry(body,
			panel->mode == EDIT_LEGACY_ACTION ? "Command" : "Menu ID",
			panel->destination, NULL);
	}

	atom_widget *vis_row = box(body, ATOM_HORIZONTAL, 8);
	atom_widget *vis_lbl = atom_label_add(vis_row, "Visibility");
	atom_style(vis_lbl, "muted");
	atom_expand(vis_lbl, 1, 0);
	atom_align(vis_lbl, ATOM_START, ATOM_CENTER);
	panel->visibility_btn = button(vis_row, "Shown", "flat", toggle_visibility, NULL);
	atom_min_size(panel->visibility_btn, 72, 0);
	panel->visibility_note = atom_label_add(body, "");
	atom_style(panel->visibility_note, "small");
	atom_label_wrap_set(panel->visibility_note, true);
	update_visibility_ui();

	panel->modal_error = atom_label_add(body, "");
	atom_style(panel->modal_error, "danger");
	atom_label_wrap_set(panel->modal_error, true);
	atom_visible_set(panel->modal_error, false);
	if (panel->program_entry)
		program_changed(panel->program_entry, NULL);

	atom_widget *footer = box(body, ATOM_HORIZONTAL, 6);
	atom_widget *left = box(footer, ATOM_HORIZONTAL, 6);
	atom_expand(left, 1, 0);
	if (!panel->id && panel->mode == EDIT_PROGRAM)
		button(left, "Choose Installed App…", "flat", pick_from_modal, GINT_TO_POINTER(PICK_APP));
	button(footer, "Cancel", "flat", cancel_modal, NULL);
	button(footer, "Save", "accent", save_modal, NULL);

	atom_dialog_open(body, panel->name_entry);
}

static bool reorder_focused_row(int delta)
{
	if (!panel->rows)
		return false;
	for (size_t i = 0; i < panel->rows->len; i++) {
		struct ql_row *r = g_ptr_array_index(panel->rows, i);
		enum focus_kind kind = QL_FOCUS_NONE;
		if (atom_focused(r->up))
			kind = QL_FOCUS_UP;
		else if (atom_focused(r->down))
			kind = QL_FOCUS_DOWN;
		else if (atom_focused(r->edit))
			kind = QL_FOCUS_EDIT;
		else if (atom_focused(r->del))
			kind = QL_FOCUS_DEL;
		if (kind != QL_FOCUS_NONE) {
			move_item(r->id, delta, kind);
			return true;
		}
	}
	return false;
}

bool quicklaunch_open(atom_widget *parent, void (*on_done)(void))
{
	if (panel)
		return true;
	atom_widget *root = box(parent, ATOM_VERTICAL, 0);
	if (!root || atom_on(root, ATOM_DESTROY, destroyed, NULL) < 0) {
		atom_del(root);
		return false;
	}
	panel = g_new0(struct quicklaunch_panel, 1);
	panel->root = root;
	panel->done = on_done;
	panel->matches = g_ptr_array_new();
	panel->programs = g_ptr_array_new_with_free_func(g_free);
	panel->rows = g_ptr_array_new_with_free_func(ql_row_free);
	atom_expand(root, 1, 1);
	show_shortcuts();
	return true;
}

void quicklaunch_close(void)
{
	if (panel)
		atom_del(panel->root);
}

bool quicklaunch_active(void)
{
	return panel != NULL;
}

bool quicklaunch_key(uint32_t code, unsigned mods)
{
	if (mods == ATOM_MOD_ALT && panel->view == SHORTCUTS) {
		if (code == ATOM_KEY_UP)
			return reorder_focused_row(-1);
		if (code == ATOM_KEY_DOWN)
			return reorder_focused_row(1);
		return false;
	}
	if (mods)
		return false;
	if (code == ATOM_KEY_ESC) {
		if (panel->view == SHORTCUTS)
			panel->done();
		else
			cancel_picker(NULL, NULL);
		return true;
	}
	if (panel->view == SHORTCUTS)
		return false;
	if (atom_focused(panel->results) && (code == ATOM_KEY_ENTER || code == ATOM_KEY_KPENTER)) {
		choose_result(NULL, NULL);
		return true;
	}
	if (atom_focused(panel->filter) && code == ATOM_KEY_DOWN) {
		atom_focus(panel->results);
		return true;
	}
	return false;
}
