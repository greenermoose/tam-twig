/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tray-private.h"

/* ---------- pure helpers (unit-tested) ---------- */

static bool str_has(const char *haystack, const char *needle)
{
	if (!haystack || !needle || !*needle)
		return false;
	DOCK_OWNED(char) *hay = dock_case_copy(haystack, -1, false);
	DOCK_OWNED(char) *ndl = dock_case_copy(needle, -1, false);
	return strstr(hay, ndl) != NULL;
}

/* Mirrors TrayModel.js itemNamed: match on id or title. */
bool tray_item_named(const char *id, const char *title, const char *name)
{
	return str_has(id, name) || str_has(title, name);
}

static bool entry_has_id(tam_jtree *entry, const char *id)
{
	if (!tam_jtree_is_type(entry, TAM_JTREE_OBJECT) || !id)
		return false;
	const char *eid = tam_jtree_str(entry, "id", "");
	return eid[0] && !strcmp(eid, id);
}

/* Mirrors TrayModel.js layoutHasWidget over the layout document. */
bool tray_layout_has_widget(tam_jtree *layout, const char *id)
{
	tam_jtree *sections = tam_jtree_object_get(layout, "layout");
	if (!tam_jtree_is_type(sections, TAM_JTREE_OBJECT))
		return false;
	static const char *const names[] = {"left", "center", "right", NULL};
	for (size_t s = 0; names[s]; s++) {
		tam_jtree *list = tam_jtree_object_get(sections, names[s]);
		if (!tam_jtree_is_type(list, TAM_JTREE_ARRAY))
			continue;
		size_t n = tam_jtree_array_length(list);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *entry = tam_jtree_array_get_idx(list, i);
			if (tam_jtree_is_type(entry, TAM_JTREE_STRING)) {
				const char *str = tam_jtree_get_string(entry);
				if (str && !strcmp(str, id))
					return true;
			} else if (entry_has_id(entry, id)) {
				return true;
			}
		}
	}
	return false;
}

/* Mirrors TrayModel.js ownedByShell: LocalSend's tray surface is all it
 * has, and Dropbox duplicates the owned widget when laid out. */
bool tray_owned_by_shell(const struct tray_item *item, bool has_dropbox)
{
	if (tray_item_named(item->id, item->title, "localsend"))
		return true;
	if (has_dropbox && tray_item_named(item->id, item->title, "dropbox"))
		return true;
	return false;
}

static bool is_passive(const struct tray_item *item)
{
	return !item->status || !strcmp(item->status, "Passive");
}

bool tray_list_has(dock_list *list, const char *id)
{
	if (!id || !list)
		return false;
	for (size_t i = 0; i < list->len; i++) {
		if (!strcmp((list)->data[i], id))
			return true;
	}
	return false;
}

/* Bucket indices into items, mirroring Tray.qml bucket(): tray order,
 * skipping passive and shell-owned entries. */
tam_vec_t *tray_bucket(bool want_pinned, bool want_all)
{
	tam_vec_t *out = dock_vec_new(sizeof(size_t));
	if (!tray.items)
		return out;
	for (size_t i = 0; i < tray.items->len; i++) {
		struct tray_item *item = (tray.items)->data[i];
		if (is_passive(item) || tray_owned_by_shell(item, tray.dropbox_in_layout))
			continue;
		if (want_all) {
			tam_vec_push(out, &i);
			continue;
		}
		/* Hidden items never show: not pinned, not in the drawer. */
		if (tray_list_has(tray.hidden, item->id))
			continue;
		if (tray_list_has(tray.pinned, item->id) == want_pinned)
			tam_vec_push(out, &i);
	}
	return out;
}

void tray_free_icon(struct tray_icon *icon)
{
	free(icon->px);
	icon->px = NULL;
}

void tray_free_item(struct tray_item *item)
{
	if (!item)
		return;
	if (tray.menu_item == item) {
		tam_dbus_cancel(tray.tray_bus.bus, tray.menu_request);
		tray.menu_request = 0;
		tray.menu_item = NULL;
	}
	tam_dbus_cancel(tray.tray_bus.bus, item->owner_watch);
	tam_dbus_cancel(tray.tray_bus.bus, item->signal);
	tam_dbus_cancel(tray.tray_bus.bus, item->request);
	free(item->owner);
	free(item->service);
	free(item->path);
	free(item->id);
	free(item->title);
	free(item->status);
	free(item->category);
	free(item->menu_path);
	tray_free_icon(&item->icon);
	tray_free_icon(&item->overlay);
	tray_free_icon(&item->attention);
	free(item);
}

void tray_free_item_data(void *data)
{
	tray_free_item(data);
}

void tray_free_menu_data(void *data)
{
	tray_free_menu(data);
}

void tray_free_menu(struct tray_menu *menu)
{
	if (!menu)
		return;
	free(menu->label);
	free(menu->toggle);
	if (menu->children)
		dock_list_free(menu->children);
	free(menu);
}

/* Decode one StatusNotifier a(iiay) pixmap list. Each entry is width,
 * height and ARGB32 bytes in network order. Picks the largest entry that
 * fits PIXMAP_LIMIT and scales it to ICON_PX. Returns false when no
 * usable entry exists. */
bool tray_decode_pixmap(DBusMessageIter *list, struct tray_icon *out)
{
	DBusMessageIter iter, entry;
	if (!dock_bus_child(list, DBUS_TYPE_ARRAY, &iter))
		return false;
	uint32_t best[ICON_PX * ICON_PX];
	bool have = false;
	int64_t best_area = 0;
	unsigned count = 0;
	for (; count++ < 32 && dock_bus_child(&iter, DBUS_TYPE_STRUCT, &entry);
	     dbus_message_iter_next(&iter)) {
		int32_t w, h;
		if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_INT32)
			continue;
		dbus_message_iter_get_basic(&entry, &w);
		if (!dbus_message_iter_next(&entry) ||
		    dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_INT32)
			continue;
		dbus_message_iter_get_basic(&entry, &h);
		if (!dbus_message_iter_next(&entry) ||
		    dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_ARRAY ||
		    dbus_message_iter_get_element_type(&entry) != DBUS_TYPE_BYTE)
			continue;
		DBusMessageIter bytes;
		dbus_message_iter_recurse(&entry, &bytes);
		if (dbus_message_iter_get_arg_type(&bytes) != DBUS_TYPE_BYTE)
			continue;
		int nbytes = 0;
		const uint8_t *raw = NULL;
		dbus_message_iter_get_fixed_array(&bytes, &raw, &nbytes);
		if (w > 0 && h > 0 && (int64_t)w * h <= PIXMAP_LIMIT && raw &&
		    (int64_t)nbytes == (int64_t)w * h * 4) {
			int64_t area = (int64_t)w * h;
			bool better = !have || (area <= 64 * 64 && area > best_area) ||
				(best_area > 64 * 64 && area < best_area);
			if (better) {
				/* Box-average downscale, nearest on upscale. */
				for (int y = 0; y < ICON_PX; y++) {
					for (int x = 0; x < ICON_PX; x++) {
						int64_t r = 0, g = 0, b = 0, a = 0, n = 0;
						int x0 = x * w / ICON_PX, x1 = (x + 1) * w / ICON_PX;
						int y0 = y * h / ICON_PX, y1 = (y + 1) * h / ICON_PX;
						if (x1 <= x0)
							x1 = x0 + 1;
						if (y1 <= y0)
							y1 = y0 + 1;
						if (x0 < 0)
							x0 = 0;
						if (y0 < 0)
							y0 = 0;
						if (x1 > w)
							x1 = w;
						if (y1 > h)
							y1 = h;
						for (int sy = y0; sy < y1; sy++) {
							for (int sx = x0; sx < x1; sx++) {
								size_t o = ((size_t)sy * w + sx) * 4;
								uint32_t v = ((uint32_t)raw[o] << 24) |
									((uint32_t)raw[o + 1] << 16) |
									((uint32_t)raw[o + 2] << 8) |
									(uint32_t)raw[o + 3];
								a += (v >> 24) & 0xff;
								r += (v >> 16) & 0xff;
								g += (v >> 8) & 0xff;
								b += v & 0xff;
								n++;
							}
						}
						if (n > 0) {
							best[y * ICON_PX + x] =
								((uint32_t)(a / n) << 24) |
								((uint32_t)(r / n) << 16) |
								((uint32_t)(g / n) << 8) |
								(uint32_t)(b / n);
						} else {
							best[y * ICON_PX + x] = 0;
						}
					}
				}
				have = true;
				best_area = area;
			}
		}
	}
	if (!have)
		return false;
	out->px = malloc(sizeof best);
	if (out->px)
		memcpy(out->px, best, sizeof best);
	return out->px != NULL;
}

/* Procedural placeholder icon: a rounded-square shade derived from the
 * id hash, used when an item ships no pixmap (IconName-only items). */
void tray_placeholder_icon(const char *id, struct tray_icon *out)
{
	uint32_t hash = 5381;
	for (const unsigned char *c = (const unsigned char *)(id ? id : "?"); *c; ++c)
		hash = hash * 33 + (int8_t)*c;
	uint8_t base[3] = {
		(uint8_t)(90 + hash % 120),
		(uint8_t)(90 + (hash >> 8) % 120),
		(uint8_t)(90 + (hash >> 16) % 120),
	};
	out->px = tam_reallocarray(NULL, ICON_PX * ICON_PX, sizeof(uint32_t));
	if (!out->px)
		return;
	for (int y = 0; y < ICON_PX; y++) {
		for (int x = 0; x < ICON_PX; x++) {
			int dx = MIN(x, ICON_PX - 1 - x);
			int dy = MIN(y, ICON_PX - 1 - y);
			int edge = MIN(dx, dy);
			uint8_t shade = edge > 2 ? 255 : (uint8_t)(150 + 35 * edge);
			out->px[y * ICON_PX + x] = (0xffu << 24) |
				((uint32_t)(base[0] * shade / 255) << 16) |
				((uint32_t)(base[1] * shade / 255) << 8) |
				(uint32_t)(base[2] * shade / 255);
		}
	}
}

/* ---------- publish ---------- */

const char *tray_item_name(const struct tray_item *item)
{
	if (item->title && *item->title)
		return item->title;
	if (item->id && *item->id)
		return item->id;
	return item->service ? item->service : "?";
}

static char *build_tooltip(void)
{
	dock_text *tip = dock_text_new(NULL);
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	for (size_t i = 0; i < all->len; i++) {
		struct tray_item *item = tray.items->data[DOCK_VEC_AT(all, size_t, i)];
		dock_text_printf(tip, "%s%s\n", tray_item_name(item),
			!strcmp(item->status ? item->status : "", "NeedsAttention") ?
			" !" : "");
	}
	if (all->len == 0)
		dock_text_append(tip, "No tray items\n");
	dock_text_printf(tip, "\ntamlinux.tray v%s", TRAY_VERSION);
	return dock_text_take(tip);
}

void tray_publish(void)
{
	free(tray.tooltip);
	tray.tooltip = build_tooltip();
	if (tray.changed_cb)
		tray.changed_cb();
}

/* ---------- settings ---------- */

void tray_parse_settings(tam_jtree *settings)
{
	dock_list_trim(tray.pinned, 0);
	dock_list_trim(tray.hidden, 0);
	if (!tam_jtree_is_type(settings, TAM_JTREE_OBJECT))
		return;
	tam_jtree *list = tam_jtree_object_get(settings, "pinned");
	if (tam_jtree_is_type(list, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(list);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *row = tam_jtree_array_get_idx(list, i);
			if (!tam_jtree_is_type(row, TAM_JTREE_STRING))
				continue;
			const char *str = tam_jtree_get_string(row);
			if (str && *str)
				dock_list_add(tray.pinned, dock_duplicate(str));
		}
	}
	list = tam_jtree_object_get(settings, "hidden");
	if (tam_jtree_is_type(list, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(list);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *row = tam_jtree_array_get_idx(list, i);
			if (!tam_jtree_is_type(row, TAM_JTREE_STRING))
				continue;
			const char *str = tam_jtree_get_string(row);
			if (str && *str)
				dock_list_add(tray.hidden, dock_duplicate(str));
		}
	}
}
