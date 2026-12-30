/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "go-private.h"
#include "quicklaunch-panel.h"

enum view { SHORTCUTS, PICK_APP, EDIT_SHORTCUT };

struct quicklaunch_panel {
	atom_widget *root, *page, *name_entry, *destination_entry, *error;
	atom_widget *filter, *apps, *choose;
	GPtrArray *matches;
	void (*done)(void);
	enum view view;
	unsigned revision;
	char *id, *name, *destination;
	const char *field;
};

static struct quicklaunch_panel *panel;

static void show_shortcuts(void);
static void show_picker(void);
static void show_form(void);

static void clear_draft(void)
{
	g_clear_pointer(&panel->id, g_free);
	g_clear_pointer(&panel->name, g_free);
	g_clear_pointer(&panel->destination, g_free);
	panel->field = NULL;
}

static void destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	clear_draft();
	g_ptr_array_unref(panel->matches);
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

static atom_widget *page(enum view view, const char *title)
{
	atom_del(panel->page);
	panel->name_entry = panel->destination_entry = panel->error = NULL;
	panel->view = view;
	panel->page = box(panel->root, ATOM_VERTICAL, 8);
	atom_expand(panel->page, 1, 1);
	atom_style(atom_label_add(panel->page, title), "heading");
	return panel->page;
}

static void done(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	panel->done();
}

static void back(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	if (panel->view == PICK_APP && panel->id)
		show_form();
	else if (panel->view == EDIT_SHORTCUT && !panel->id) {
		clear_draft();
		show_picker();
	} else {
		show_shortcuts();
	}
}

static void add_shortcut(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	clear_draft();
	panel->revision = go_host.catalog_revision();
	show_picker();
}

static void edit_shortcut(atom_widget *widget, void *data)
{
	(void)data;
	const char *id = atom_data_get(widget);
	tam_jtree *row = go_member(go_catalog_rows(), id);
	if (!row) {
		show_shortcuts();
		return;
	}
	clear_draft();
	panel->revision = go_host.catalog_revision();
	panel->id = g_strdup(id);
	panel->name = g_strdup(go_jstr(row, "label"));
	static const char *const fields[] = { "action", "desktop", "target" };
	for (size_t i = 0; i < G_N_ELEMENTS(fields); i++) {
		const char *destination = go_jstr(row, fields[i]);
		if (*destination) {
			panel->field = fields[i];
			panel->destination = g_strdup(destination);
			break;
		}
	}
	show_form();
}

static void free_item_id(atom_widget *widget, void *data)
{
	(void)data;
	g_free(atom_data_get(widget));
}

static void show_shortcuts(void)
{
	clear_draft();
	atom_widget *view = page(SHORTCUTS, "Manage Quick Launch");
	atom_widget *tools = box(view, ATOM_HORIZONTAL, 6);
	atom_widget *add = button(tools, "Add Item", "accent", add_shortcut, NULL);
	button(tools, "Done", NULL, done, NULL);

	atom_widget *scroll = atom_scroller_add(view);
	atom_expand(scroll, 1, 1);
	atom_widget *list = box(scroll, ATOM_VERTICAL, 4);
	atom_expand(list, 1, 0);
	atom_align(list, ATOM_FILL, ATOM_START);
	size_t count = 0;
	atom_widget *group = NULL;
	tam_jtree *catalog = go_catalog_rows();
	tam_jtree_object_foreach(catalog, id, row) {
		if (!menu_descendant(catalog, id, "quicklaunch"))
			continue;
		/* Keep the list usable past Atom's per-box child limit. */
		if (count++ % 128 == 0)
			group = box(list, ATOM_VERTICAL, 4);
		const char *name = go_jstr(row, "label");
		g_autofree char *path = strcmp(go_jstr(row, "parent"), "quicklaunch") ? go_path(id) : NULL;
		g_autofree char *label = g_strconcat(path ? path : "", path ? " › " : "", name,
			go_quicklaunch_shown(id) ? "" : " (hidden)", NULL);
		atom_widget *item = button(group, label, "flat", edit_shortcut, NULL);
		atom_data_set(item, g_strdup(id));
		atom_on(item, ATOM_DESTROY, free_item_id, NULL);
	}
	if (!count)
		atom_style(atom_label_add(list, "No shortcuts yet."), "muted");
	atom_focus(add);
}

static void app_row_build(atom_widget *row, void *data)
{
	(void)data;
	atom_widget *label = atom_label_add(row, "");
	atom_expand(label, 1, 0);
	atom_data_set(row, label);
}

static void app_row_fill(atom_widget *row, size_t index, void *data)
{
	(void)data;
	const struct go_app *app = g_ptr_array_index(panel->matches, index);
	g_autofree char *label = app->twin ? g_strdup_printf("%s · %s", app->label, app->id) : NULL;
	atom_label_text_set(atom_data_get(row), label ? label : app->label);
}

static void filter_apps(atom_widget *entry, void *data)
{
	(void)data;
	g_autofree char *query = g_utf8_casefold(atom_entry_text_get(entry), -1);
	g_strstrip(query);
	g_ptr_array_set_size(panel->matches, 0);
	for (size_t i = 0; go.apps && i < go.apps->len; i++) {
		const struct go_app *app = g_ptr_array_index(go.apps, i);
		g_autofree char *label = g_utf8_casefold(app->label, -1);
		g_autofree char *id = g_utf8_casefold(app->id, -1);
		if (menu_desktop_id(app->id) && (strstr(label, query) || strstr(id, query)))
			g_ptr_array_add(panel->matches, (void *)app);
	}
	atom_list_count_set(panel->apps, panel->matches->len);
	atom_list_selected_set(panel->apps, 0);
	atom_disabled_set(panel->choose, panel->matches->len == 0);
}

static void choose_app(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	size_t at = atom_list_selected_get(panel->apps);
	if (at >= panel->matches->len)
		return;
	const struct go_app *app = g_ptr_array_index(panel->matches, at);
	if (!panel->id) {
		g_free(panel->name);
		panel->name = g_strdup(app->label);
	}
	panel->field = "desktop";
	g_free(panel->destination);
	panel->destination = g_strdup(app->id);
	show_form();
}

static void custom_command(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	panel->field = "action";
	show_form();
}

static void show_picker(void)
{
	atom_widget *view = page(PICK_APP, panel->id ? "Change App" : "Add to Quick Launch");
	panel->filter = atom_entry_add(view);
	atom_style(panel->filter, "search");
	atom_entry_placeholder_set(panel->filter, "Find an installed app");
	panel->apps = atom_list_add(view, GO_ROW_H, app_row_build, app_row_fill, NULL);
	atom_expand(panel->apps, 1, 1);
	if (!panel->id)
		button(view, "Custom Command", NULL, custom_command, NULL);
	atom_widget *tools = box(view, ATOM_HORIZONTAL, 6);
	panel->choose = button(tools, "Choose App", "accent", choose_app, NULL);
	button(tools, "Cancel", "flat", back, NULL);
	atom_on(panel->filter, ATOM_CHANGED, filter_apps, NULL);
	atom_on(panel->filter, ATOM_ACTIVATED, choose_app, NULL);
	filter_apps(panel->filter, NULL);
	atom_focus(panel->filter);
}

static void show_error(const char *error)
{
	atom_label_text_set(panel->error, error);
	atom_visible_set(panel->error, true);
}

static void save(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	struct menu_shortcut_edit edit = {
		.id = panel->id,
		.label = atom_entry_text_get(panel->name_entry),
		.field = panel->field,
		.destination = panel->destination_entry ? atom_entry_text_get(panel->destination_entry) :
			panel->destination,
	};
	const char *error = go_host.save_shortcut(panel->revision, &edit);
	if (error)
		show_error(error);
	else
		show_shortcuts();
}

static void remove_answer(atom_widget *owner, bool accepted, void *data)
{
	(void)owner;
	(void)data;
	if (!accepted)
		return;
	struct menu_shortcut_edit edit = { .id = panel->id };
	const char *error = go_host.save_shortcut(panel->revision, &edit);
	if (error)
		show_error(error);
	else
		show_shortcuts();
}

static void remove_shortcut(atom_widget *widget, void *data)
{
	(void)data;
	const char *name = go_jstr(go_member(go_catalog_rows(), panel->id), "label");
	g_autofree char *message = g_strdup_printf("Remove “%s” and any items inside it?", name);
	if (atom_confirm(widget, "Remove Quick Launch item", message, "Remove", remove_answer, NULL) < 0)
		show_error("Could not open the removal confirmation.");
}

static void change_app(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	g_free(panel->name);
	panel->name = g_strdup(atom_entry_text_get(panel->name_entry));
	show_picker();
}

static atom_widget *field(atom_widget *view, const char *label, const char *value)
{
	atom_style(atom_label_add(view, label), "muted");
	atom_widget *entry = atom_entry_add(view);
	atom_entry_text_set(entry, value);
	atom_on(entry, ATOM_ACTIVATED, save, NULL);
	return entry;
}

static void show_form(void)
{
	atom_widget *view = page(EDIT_SHORTCUT, panel->id ? "Edit Quick Launch item" : "New Quick Launch item");
	atom_widget *scroll = atom_scroller_add(view);
	atom_expand(scroll, 1, 1);
	atom_widget *form = box(scroll, ATOM_VERTICAL, 6);
	atom_expand(form, 1, 0);
	atom_align(form, ATOM_FILL, ATOM_START);
	panel->name_entry = field(form, "Name", panel->name);
	if (g_strcmp0(panel->field, "desktop") == 0) {
		const struct go_app *app = go_app_by_id(panel->destination);
		atom_style(atom_label_add(form, "App"), "muted");
		atom_label_add(form, app ? app->label : panel->destination);
		if (panel->id)
			button(form, "Change App", "flat", change_app, NULL);
	} else if (panel->field) {
		panel->destination_entry = field(form, !strcmp(panel->field, "action") ? "Command" : "Menu ID",
			panel->destination);
	}
	panel->error = atom_label_add(form, "");
	atom_style(panel->error, "danger");
	atom_label_wrap_set(panel->error, true);
	atom_visible_set(panel->error, false);
	atom_widget *tools = box(form, ATOM_HORIZONTAL, 6);
	button(tools, "Save", "accent", save, NULL);
	button(tools, "Cancel", "flat", back, NULL);
	if (panel->id)
		button(form, "Remove", "danger", remove_shortcut, NULL);
	atom_focus(panel->name_entry);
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
	if (mods)
		return false;
	if (code == ATOM_KEY_ESC) {
		if (panel->view == SHORTCUTS)
			panel->done();
		else
			back(NULL, NULL);
		return true;
	}
	if (panel->view != PICK_APP)
		return false;
	if (atom_focused(panel->apps) && (code == ATOM_KEY_ENTER || code == ATOM_KEY_KPENTER)) {
		choose_app(NULL, NULL);
		return true;
	}
	if (atom_focused(panel->filter) && code == ATOM_KEY_DOWN) {
		atom_focus(panel->apps);
		return true;
	}
	return false;
}
