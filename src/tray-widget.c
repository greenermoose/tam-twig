/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tray-private.h"

struct tray_state tray;

static void clear_items(void)
{
	if (tray.items)
		dock_list_trim(tray.items, 0);
}

static struct tray_item *find_item(const char *service, const char *path)
{
	if (!tray.items)
		return NULL;
	for (size_t i = 0; i < tray.items->len; i++) {
		struct tray_item *item = (tray.items)->data[i];
		if (!strcmp(item->service, service) && !strcmp(item->path, path))
			return item;
	}
	return NULL;
}

/* ---------- D-Bus host ---------- */

void tray_split_service_path(const char *registered, char **service,
	char **path)
{
	const char *slash = strchr(registered, '/');
	if (slash) {
		*service = strndup(registered, (size_t)(slash - registered));
		*path = dock_duplicate(slash);
	} else {
		*service = dock_duplicate(registered);
		*path = dock_duplicate(DEFAULT_ITEM_PATH);
	}
}

static char *property_string(DBusMessageIter dict, const char *key)
{
	DBusMessageIter value;
	const char *text = dock_bus_dict(dict, key, &value) ? dock_bus_string(&value) : NULL;
	return text ? strdup(text) : NULL;
}

static void use_pixmaps(struct tray_item *item, DBusMessageIter props)
{
	tray_free_icon(&item->icon);
	tray_free_icon(&item->overlay);
	tray_free_icon(&item->attention);
	DBusMessageIter list;
	if (dock_bus_dict(props, "IconPixmap", &list))
		tray_decode_pixmap(&list, &item->icon);
	if (dock_bus_dict(props, "OverlayIconPixmap", &list))
		tray_decode_pixmap(&list, &item->overlay);
	if (dock_bus_dict(props, "AttentionIconPixmap", &list))
		tray_decode_pixmap(&list, &item->attention);
	if (!item->icon.px)
		tray_placeholder_icon(item->id, &item->icon);
	item->has_icon = item->icon.px != NULL;
}

static void item_reply(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	struct tray_item *item = data;
	item->request = 0;
	DBusMessageIter args, props;
	if (status != TAM_DBUS_OK || !dbus_message_iter_init(reply, &args) ||
	    !dock_bus_child(&args, DBUS_TYPE_ARRAY, &props))
		return;
	free(item->id);
	free(item->title);
	free(item->status);
	free(item->category);
	char *previous_menu = item->menu_path;
	item->id = property_string(props, "Id");
	if (!item->id || !*item->id) {
		free(item->id);
		item->id = strdup(item->service);
	}
	item->title = property_string(props, "Title");
	item->status = property_string(props, "Status");
	if (!item->status)
		item->status = strdup("Active");
	item->category = property_string(props, "Category");
	item->item_is_menu = dock_bus_property(props, "ItemIsMenu", false);
	item->menu_path = property_string(props, "Menu");
	if (item->menu_path && !dbus_validate_path(item->menu_path, NULL))
		DOCK_CLEAR(&item->menu_path, free);
	if (tray.menu_item == item && dock_strcmp(previous_menu, item->menu_path))
		tray_clear_menu();
	free(previous_menu);
	use_pixmaps(item, props);
	tray_publish();
	if (tray.open_panel)
		tray_render_panel();
}

static void refresh_item(struct tray_item *item)
{
	if (!tray.tray_bus.bus || !item->owner)
		return;
	tam_dbus_cancel(tray.tray_bus.bus, item->request);
	item->request = dock_bus_send(tray.tray_bus.bus,
		dock_bus_get(item->owner, item->path, ITEM_IFACE, NULL),
		item->owner, "a{sv}", DBUS_TIMEOUT_MS, item_reply, item);
}

static void on_item_signal(DBusMessage *message, void *data)
{
	const char *signal = dbus_message_get_member(message);
	if (signal && !strncmp(signal, "New", 3))
		refresh_item(data);
}

static void on_item_owner(const char *owner, void *data)
{
	struct tray_item *item = data;
	tam_dbus_cancel(tray.tray_bus.bus, item->signal);
	tam_dbus_cancel(tray.tray_bus.bus, item->request);
	item->signal = item->request = 0;
	if (tray.menu_item == item)
		tray_clear_menu();
	free(item->owner);
	item->owner = *owner ? strdup(owner) : NULL;
	/* Previous owner state must never be visible or actionable. */
	DOCK_CLEAR(&item->id, free);
	DOCK_CLEAR(&item->title, free);
	DOCK_CLEAR(&item->category, free);
	DOCK_CLEAR(&item->menu_path, free);
	DOCK_CLEAR(&item->status, free);
	tray_free_icon(&item->icon);
	tray_free_icon(&item->overlay);
	tray_free_icon(&item->attention);
	item->has_icon = false;
	item->item_is_menu = false;
	if (item->owner) {
		item->signal = tam_dbus_subscribe(tray.tray_bus.bus, item->owner, item->path,
			ITEM_IFACE, NULL, NULL, on_item_signal, item);
		refresh_item(item);
	}
	tray_publish();
	if (tray.open_panel)
		tray_render_panel();
}

static void add_item(const char *service, const char *path)
{
	if (!tray.items || tray.items->len >= ITEM_LIMIT || !service || !path ||
	    !dbus_validate_bus_name(service, NULL) || !dbus_validate_path(path, NULL) ||
	    find_item(service, path))
		return;
	struct tray_item *item = calloc(1, sizeof *item);
	if (!item)
		return;
	item->service = strdup(service);
	item->path = strdup(path);
	if (item->service && item->path)
		item->owner_watch = tam_dbus_watch_name(tray.tray_bus.bus, service, on_item_owner, item);
	if (item->owner_watch)
		dock_list_add(tray.items, item);
	else
		tray_free_item(item);
}

static void registered_item(const char *registered, bool add)
{
	char *service = NULL, *path = NULL;
	tray_split_service_path(registered, &service, &path);
	if (add) {
		add_item(service, path);
	} else if (service && path) {
		struct tray_item *item = find_item(service, path);
		if (item) {
			if (tray.menu_item == item)
				tray_clear_menu();
			dock_list_remove(tray.items, item);
			tray_publish();
			if (tray.open_panel)
				tray_render_panel();
		}
	}
	free(service);
	free(path);
}

static void registered_reply(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	(void)data;
	tray.watcher_request = 0;
	DBusMessageIter args, boxed, items_iter;
	if (status != TAM_DBUS_OK || !dbus_message_iter_init(reply, &args) ||
	    !dock_bus_child(&args, DBUS_TYPE_VARIANT, &boxed) ||
	    !dock_bus_child(&boxed, DBUS_TYPE_ARRAY, &items_iter))
		return;
	for (unsigned n = 0; n < ITEM_LIMIT &&
	     dbus_message_iter_get_arg_type(&items_iter) == DBUS_TYPE_STRING; ++n) {
		registered_item(dock_bus_string(&items_iter), true);
		dbus_message_iter_next(&items_iter);
	}
}

static void load_registered(void)
{
	tam_dbus_cancel(tray.tray_bus.bus, tray.watcher_request);
	tray.watcher_request = dock_bus_send(tray.tray_bus.bus,
		dock_bus_get(tray.watcher_owner, WATCHER_PATH, WATCHER_IFACE,
			"RegisteredStatusNotifierItems"),
		tray.watcher_owner, "v", DBUS_TIMEOUT_MS, registered_reply, NULL);
}

static void on_watcher_signal(DBusMessage *message, void *data)
{
	(void)data;
	const char *registered;
	bool add = dbus_message_has_member(message, "StatusNotifierItemRegistered");
	if ((!add && !dbus_message_has_member(message, "StatusNotifierItemUnregistered")) ||
	    !dbus_message_get_args(message, NULL, DBUS_TYPE_STRING, &registered, DBUS_TYPE_INVALID))
		return;
	registered_item(registered, add);
	if (tray.watcher_request)
		load_registered();
}

static void host_registered(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	(void)status;
	(void)reply;
	(void)data;
	tray.host_request = 0;
	if (tray.watcher_owner && tray.tray_bus.bus)
		load_registered();
}

static void host_acquired(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	(void)data;
	tray.host_request = 0;
	uint32_t code;
	if (status != TAM_DBUS_OK || !tray.watcher_owner ||
	    !dbus_message_get_args(reply, NULL, DBUS_TYPE_UINT32, &code, DBUS_TYPE_INVALID) ||
	    (code != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER &&
	     code != DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER))
		return;
	const char *name = tray.host_name;
	DBusMessage *call = dbus_message_new_method_call(tray.watcher_owner, WATCHER_PATH,
		WATCHER_IFACE, "RegisterStatusNotifierHost");
	if (call && !dbus_message_append_args(call, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) {
		dbus_message_unref(call);
		call = NULL;
	}
	tray.host_request = dock_bus_send(tray.tray_bus.bus, call, tray.watcher_owner, "",
		DBUS_TIMEOUT_MS, host_registered, NULL);
}

static DBusMessage *host_method(DBusMessage *call, void *data)
{
	(void)data;
	if (!dbus_message_is_method_call(call, DBUS_INTERFACE_INTROSPECTABLE,
	    "Introspect") || !dbus_message_has_signature(call, ""))
		return NULL;
	const char *xml =
		"<node><interface name='org.kde.StatusNotifierHost'/>"
		"<interface name='org.freedesktop.DBus.Introspectable'>"
		"<method name='Introspect'><arg type='s' direction='out'/></method>"
		"</interface></node>";
	DBusMessage *reply = dbus_message_new_method_return(call);
	if (reply && !dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID)) {
		dbus_message_unref(reply);
		return NULL;
	}
	return reply;
}

static void on_watcher_owner(const char *owner, void *data)
{
	(void)data;
	tam_dbus_cancel(tray.tray_bus.bus, tray.watcher_signal);
	tam_dbus_cancel(tray.tray_bus.bus, tray.watcher_request);
	tam_dbus_cancel(tray.tray_bus.bus, tray.host_request);
	tam_dbus_cancel(tray.tray_bus.bus, tray.host_object);
	tray.watcher_signal = tray.watcher_request = tray.host_request = tray.host_object = 0;
	tray_clear_menu();
	clear_items();
	free(tray.watcher_owner);
	tray.watcher_owner = *owner ? strdup(owner) : NULL;
	if (tray.watcher_owner) {
		tray.host_object = tam_dbus_export(tray.tray_bus.bus, "/StatusNotifierHost", host_method, NULL);
		tray.watcher_signal = tam_dbus_subscribe(tray.tray_bus.bus, tray.watcher_owner, WATCHER_PATH,
			WATCHER_IFACE, NULL, NULL, on_watcher_signal, NULL);
		DBusMessage *call = dbus_message_new_method_call(DBUS_SERVICE_DBUS, DBUS_PATH_DBUS,
			DBUS_INTERFACE_DBUS, "RequestName");
		const char *name = tray.host_name;
		uint32_t flags = DBUS_NAME_FLAG_DO_NOT_QUEUE;
		if (call && !dbus_message_append_args(call, DBUS_TYPE_STRING, &name,
		    DBUS_TYPE_UINT32, &flags, DBUS_TYPE_INVALID)) {
			dbus_message_unref(call);
			call = NULL;
		}
		tray.host_request = dock_bus_send(tray.tray_bus.bus, call, DBUS_SERVICE_DBUS, "u",
			DBUS_TIMEOUT_MS, host_acquired, NULL);
	}
	tray_publish();
	if (tray.open_panel)
		tray_render_panel();
}

void tray_start_bus(void)
{
	if (tray.offline)
		return;
	snprintf(tray.host_name, sizeof tray.host_name, "org.kde.StatusNotifierHost-%ld", (long)getpid());
	dock_bus_start(&tray.tray_bus, DBUS_BUS_SESSION, WATCHER_BUS, on_watcher_owner, NULL);
}

void tray_stop_bus(void)
{
	if (!tray.tray_bus.bus && !tray.tray_bus.retry)
		return;
	dock_bus_stop(&tray.tray_bus);
	on_watcher_owner("", NULL);
}

/* ---------- offline fixture ---------- */

void tray_load_fixture(void)
{
	const char *path = getenv("TAMLINUX_TRAY_FIXTURE");
	clear_items();
	if (!path || !*path) {
		tray_publish();
		return;
	}
	tam_jtree *doc = tam_jtree_read_file(path, 1 << 20, TAM_JTREE_OBJECT,
		NULL);
	if (!doc) {
		tray_publish();
		return;
	}
	tam_jtree *list = tam_jtree_object_get(doc, "items");
	if (tam_jtree_is_type(list, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(list);
		for (size_t i = 0; i < n && tray.items->len < ITEM_LIMIT; i++) {
			tam_jtree *row = tam_jtree_array_get_idx(list, i);
			if (!tam_jtree_is_type(row, TAM_JTREE_OBJECT))
				continue;
			const char *id = tam_jtree_str(row, "id", "");
			if (!id || !*id)
				continue;
			struct tray_item *item = calloc(1, sizeof(struct tray_item));
			item->service = dock_format("fixture.%s", id);
			item->path = dock_duplicate(DEFAULT_ITEM_PATH);
			item->id = dock_duplicate(id);
			item->title = dock_duplicate(tam_jtree_str(row, "title", id));
			item->status = dock_duplicate(tam_jtree_str(row, "status", "Active"));
			item->category = dock_duplicate("ApplicationStatus");
			item->item_is_menu = tam_jtree_is_type(
				tam_jtree_object_get(row, "menu"), TAM_JTREE_BOOL) &&
				tam_jtree_get_boolean(tam_jtree_object_get(row, "menu"));
			if (item->item_is_menu)
				item->menu_path = dock_duplicate("/FixtureMenu");
			tray_placeholder_icon(id, &item->icon);
			item->has_icon = item->icon.px != NULL;
			dock_list_add(tray.items, item);
		}
	}
	tam_jtree_put(doc);
	tray_publish();
}

/* ---------- actions ---------- */

struct tray_item *tray_nth_item(tam_vec_t *b, size_t at)
{
	if (!b || at >= b->len || !tray.items)
		return NULL;
	size_t idx = DOCK_VEC_AT(b, size_t, at);
	return idx < tray.items->len ? (tray.items)->data[idx] : NULL;
}

static void item_method(struct tray_item *item, const char *method,
	int32_t first, int32_t second)
{
	if (!item || tray.offline || !tray.tray_bus.bus || !item->owner || !item->id)
		return;
	DBusMessage *call = dbus_message_new_method_call(item->owner, item->path,
		ITEM_IFACE, method);
	if (!call)
		return;
	const char *orientation = "vertical";
	bool ok = !strcmp(method, "Scroll") ?
		dbus_message_append_args(call, DBUS_TYPE_INT32, &first,
			DBUS_TYPE_STRING, &orientation, DBUS_TYPE_INVALID) :
		dbus_message_append_args(call, DBUS_TYPE_INT32, &first,
			DBUS_TYPE_INT32, &second, DBUS_TYPE_INVALID);
	if (ok)
		dock_bus_send(tray.tray_bus.bus, call, item->owner, "", DBUS_TIMEOUT_MS, NULL, NULL);
	else
		dbus_message_unref(call);
}

void tray_activate_item(struct tray_item *item, int x, int y)
{
	if (item && !item->item_is_menu)
		item_method(item, "Activate", x, y);
}

void tray_secondary_item(struct tray_item *item, int x, int y)
{
	item_method(item, "SecondaryActivate", x, y);
}

void tray_scroll_item(struct tray_item *item, int delta)
{
	item_method(item, "Scroll", delta, 0);
}

/* ---------- D-BusMenu model ---------- */

struct tray_menu *tray_menu_new(int id)
{
	struct tray_menu *menu = calloc(1, sizeof(struct tray_menu));
	menu->id = id;
	menu->enabled = true;
	menu->visible = true;
	menu->toggle = dock_duplicate("");
	menu->children =
		dock_list_new(tray_free_menu_data);
	return menu;
}

struct tray_menu *tray_parse_layout(DBusMessageIter *node, unsigned depth,
	unsigned *budget)
{
	DBusMessageIter fields, props, kids, value;
	int32_t id;
	if (depth > 24 || !*budget || !dock_bus_child(node, DBUS_TYPE_STRUCT, &fields) ||
	    dbus_message_iter_get_arg_type(&fields) != DBUS_TYPE_INT32)
		return NULL;
	dbus_message_iter_get_basic(&fields, &id);
	if (!dbus_message_iter_next(&fields) || !dock_bus_child(&fields, DBUS_TYPE_ARRAY, &props) ||
	    !dbus_message_iter_next(&fields) || !dock_bus_child(&fields, DBUS_TYPE_ARRAY, &kids))
		return NULL;
	--*budget;
	struct tray_menu *menu = tray_menu_new(id);
	menu->label = property_string(props, "label");
	if (!menu->label)
		menu->label = strdup("");
	char *type = property_string(props, "type");
	menu->separator = type && !strcmp(type, "separator");
	free(type);
	menu->enabled = dock_bus_property(props, "enabled", true);
	menu->visible = dock_bus_property(props, "visible", true);
	free(menu->toggle);
	menu->toggle = property_string(props, "toggle-type");
	if (!menu->toggle)
		menu->toggle = strdup("");
	if (dock_bus_dict(props, "toggle-state", &value) &&
	    dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_INT32)
		dbus_message_iter_get_basic(&value, &menu->toggle_state);
	for (unsigned n = 0; n < 256 && *budget && dock_bus_child(&kids, DBUS_TYPE_VARIANT, &value);
	     ++n, dbus_message_iter_next(&kids)) {
		struct tray_menu *sub = tray_parse_layout(&value, depth + 1, budget);
		if (sub)
			dock_list_add(menu->children, sub);
	}
	return menu;
}

void tray_free_menu_view(struct menu_view *view)
{
	if (!view)
		return;
	tray_free_menu(view->root);
	if (view->stack)
		dock_list_free(view->stack);
	free(view->service);
	free(view->path);
	free(view->title);
	free(view);
}

void tray_clear_menu(void)
{
	tam_dbus_cancel(tray.tray_bus.bus, tray.menu_request);
	tray.menu_request = 0;
	tray.menu_item = NULL;
	tray_free_menu_view(tray.open_menu_view);
	tray.open_menu_view = NULL;
}

static void menu_reply(enum tam_dbus_status status, DBusMessage *reply, void *data)
{
	(void)data;
	tray.menu_request = 0;
	if (!tray.open_panel || !tray.menu_item)
		return;
	struct tray_item *item = tray.menu_item;
	DBusMessageIter args;
	unsigned budget = 512;
	struct tray_menu *root = NULL;
	if (status == TAM_DBUS_OK && dbus_message_iter_init(reply, &args) &&
	    dbus_message_iter_next(&args))
		root = tray_parse_layout(&args, 0, &budget);
	if (root) {
		struct menu_view *view = calloc(1, sizeof(struct menu_view));
		view->root = root;
		view->stack = dock_list_new(NULL);
		view->service = strdup(item->owner);
		view->path = strdup(item->menu_path);
		view->title = strdup(tray_item_name(item));
		tray.open_menu_view = view;
	} else {
		tray.menu_item = NULL;
	}
	tray_render_panel();
}

bool tray_fetch_menu(struct tray_item *item)
{
	tray_clear_menu();
	if (!item || tray.offline || !tray.tray_bus.bus || !item->owner || !item->menu_path)
		return false;
	DBusMessage *call = dbus_message_new_method_call(item->owner, item->menu_path,
		MENU_IFACE, "GetLayout");
	if (!call)
		return false;
	DBusMessageIter args, properties = DBUS_MESSAGE_ITER_INIT_CLOSED;
	dbus_message_iter_init_append(call, &args);
	int32_t root = 0, depth = 24;
	if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &root) ||
	    !dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &depth) ||
	    !dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "s", &properties) ||
	    !dbus_message_iter_close_container(&args, &properties)) {
		dbus_message_iter_abandon_container_if_open(&args, &properties);
		dbus_message_unref(call);
		return false;
	}
	tray.menu_request = dock_bus_send(tray.tray_bus.bus, call, item->owner,
		"u(ia{sv}av)", DBUS_TIMEOUT_MS, menu_reply, NULL);
	if (tray.menu_request)
		tray.menu_item = item;
	return tray.menu_request != 0;
}

void tray_send_menu_event(struct tray_menu *row)
{
	if (!tray.open_menu_view || !tray.tray_bus.bus || tray.offline || !row ||
	    !tray.open_menu_view->service || !tray.open_menu_view->path)
		return;
	DBusMessage *call = dbus_message_new_method_call(tray.open_menu_view->service,
		tray.open_menu_view->path, MENU_IFACE, "Event");
	if (!call)
		return;
	DBusMessageIter args, variant = DBUS_MESSAGE_ITER_INIT_CLOSED;
	dbus_message_iter_init_append(call, &args);
	int32_t id = row->id;
	const char *event = "clicked", *detail = "";
	uint32_t stamp = (uint32_t)atom_now_ms();
	if (dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &id) &&
	    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &event) &&
	    dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "s", &variant) &&
	    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &detail) &&
	    dbus_message_iter_close_container(&args, &variant) &&
	    dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &stamp)) {
		dock_bus_send(tray.tray_bus.bus, call, tray.open_menu_view->service, "",
			DBUS_TIMEOUT_MS, NULL, NULL);
	} else {
		dbus_message_iter_abandon_container_if_open(&args, &variant);
		dbus_message_unref(call);
	}
}

struct tray_menu *tray_menu_level(void)
{
	if (!tray.open_menu_view || !tray.open_menu_view->root)
		return NULL;
	if (tray.open_menu_view->stack->len == 0)
		return tray.open_menu_view->root;
	return tray.open_menu_view->stack->data[tray.open_menu_view->stack->len - 1];
}

int tray_all_index_of(const struct tray_item *item)
{
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	for (size_t i = 0; i < all->len; i++) {
		size_t idx = DOCK_VEC_AT(all, size_t, i);
		if (idx < tray.items->len && (tray.items)->data[idx] == item)
			return (int)i;
	}
	return -1;
}
