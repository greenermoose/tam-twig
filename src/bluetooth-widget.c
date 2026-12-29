/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bluetooth-private.h"

struct bluetooth_state bluetooth;

static const char *const phrases[] = {
	"Untangling wires", "Streaming vikings", "Pairing mysteries",
	"Herding headsets", "Taming radios", "Summoning speakers",
	"Wrangling codecs", "Polishing packets"
};

/* ---------- pure helpers (unit-tested) ---------- */

bool bluetooth_is_uuid_like(const char *value)
{
	if (!value || !*value)
		return false;
	size_t len = strlen(value);
	if (len == 36) {
		/* 8-4-4-4-12 */
		for (size_t i = 0; i < len; i++) {
			char c = value[i];
			if (i == 8 || i == 13 || i == 18 || i == 23) {
				if (c != '-')
					return false;
			} else if (!ascii_hex(c)) {
				return false;
			}
		}
		return true;
	}
	if (len == 32) {
		for (size_t i = 0; i < len; i++)
			if (!ascii_hex(value[i]))
				return false;
		return true;
	}
	if (len >= 6 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
		for (size_t i = 2; i < len; i++)
			if (!ascii_hex(value[i]))
				return false;
		return true;
	}
	return false;
}

bool bluetooth_is_address_like(const char *value)
{
	if (!value)
		return false;
	size_t len = strlen(value);
	if (len != 17)
		return false;
	for (size_t i = 0; i < len; i++) {
		if (i % 3 == 2) {
			if (value[i] != ':' && value[i] != '-')
				return false;
		} else if (!ascii_hex(value[i])) {
			return false;
		}
	}
	return true;
}

bool bluetooth_valid_address(const char *value)
{
	if (!value || strlen(value) != 17)
		return false;
	for (size_t i = 0; i < 17; i++) {
		if (i % 3 == 2) {
			if (value[i] != ':')
				return false;
		} else if (!ascii_hex(value[i])) {
			return false;
		}
	}
	return true;
}

bool bluetooth_has_human_name(const char *name)
{
	const char *label = name ? name : "";
	while (*label && ascii_space(*label))
		label++;
	if (!*label)
		return false;
	return !bluetooth_is_uuid_like(label) && !bluetooth_is_address_like(label);
}

const char *bluetooth_device_label(const struct bt_device *dev)
{
	if (!dev)
		return "";
	return dev->name[0] ? dev->name : "";
}

static int cmp_device_label(const void * a, const void * b)
{
	const struct bt_device *const *da = a;
	const struct bt_device *const *db = b;
	return dock_ascii_compare(bluetooth_device_label(*da), bluetooth_device_label(*db));
}

const char *bluetooth_icon(bool present, bool on, bool has_connected)
{
	if (!present)
		return "";
	if (!on)
		return BLUETOOTH_GLYPH_OFF;
	if (has_connected)
		return BLUETOOTH_GLYPH_CONNECTED;
	return BLUETOOTH_GLYPH_ON;
}

const char *bluetooth_hero_status_text(bool present, bool on, size_t phrase_index)
{
	if (!present)
		return "No adapter";
	if (!on)
		return "Turned Off";
	return phrases[phrase_index % TAM_ARRAY_LEN(phrases)];
}

const char *bluetooth_section_for_device(const struct bt_device *dev)
{
	if (!dev)
		return "";
	if (dev->connected)
		return "connected";
	if (dev->paired || dev->trusted)
		return "known";
	return "discovered";
}

const char *bluetooth_scroll_section_title(const char *section, bool first_of_section)
{
	if (!first_of_section)
		return "";
	if (!strcmp(section, "known"))
		return "PAIRED";
	if (!strcmp(section, "discovered"))
		return "AVAILABLE";
	return "";
}

bool bluetooth_forget_available(const char *section)
{
	return section && (!strcmp(section, "known") || !strcmp(section, "connected"));
}

char *bluetooth_device_status_text(const struct bt_device *dev, const char *section)
{
	if (!dev)
		return dock_duplicate("");
	if (!strcmp(dev->pending, "forgetting"))
		return dock_duplicate("Forgetting…");
	if (!strcmp(dev->pending, "disconnecting"))
		return dock_duplicate("Disconnecting…");
	if (dev->connected) {
		if (dev->battery_available)
			return dock_format("%d%%", dev->battery_percent);
		return dock_duplicate(section && !strcmp(section, "connected") ? "" : "Connected");
	}
	if (!strcmp(dev->pending, "connecting"))
		return dock_duplicate("Connecting…");
	return dock_duplicate("");
}

static void normalize_address(const char *in, char *out, size_t out_n)
{
	size_t j = 0;
	for (size_t i = 0; in && in[i] && j + 1 < out_n; i++) {
		if (ascii_hex(in[i]))
			out[j++] = (char)ascii_lower(in[i]);
	}
	out[j] = '\0';
}

bool bluetooth_address_in_text(const char *haystack, const char *address)
{
	char want[32];
	char have[512];
	normalize_address(address, want, sizeof(want));
	normalize_address(haystack, have, sizeof(have));
	return want[0] && strstr(have, want) != NULL;
}

/* ---------- device list helpers ---------- */

void bluetooth_free_device(void * p)
{
	free(p);
}

static void clear_devices(void)
{
	if (bluetooth.devices)
		dock_list_trim(bluetooth.devices, 0);
}

struct bt_device *bluetooth_find_device(const char *address)
{
	if (!bluetooth.devices || !address)
		return NULL;
	for (size_t i = 0; i < bluetooth.devices->len; i++) {
		struct bt_device *d = (bluetooth.devices)->data[i];
		if (!dock_ascii_compare(d->address, address))
			return d;
	}
	return NULL;
}

size_t bluetooth_connected_count(void)
{
	size_t n = 0;
	if (!bluetooth.devices)
		return 0;
	for (size_t i = 0; i < bluetooth.devices->len; i++) {
		struct bt_device *d = (bluetooth.devices)->data[i];
		if (d->connected && bluetooth_has_human_name(d->name))
			n++;
	}
	return n;
}

void bluetooth_sync_pending(void)
{
	if (!bluetooth.devices)
		return;
	for (size_t i = 0; i < bluetooth.devices->len; i++) {
		struct bt_device *d = (bluetooth.devices)->data[i];
		if (!d->pending[0])
			continue;
		if (!strcmp(d->pending, "connecting") && d->connected)
			d->pending[0] = '\0';
		else if (!strcmp(d->pending, "disconnecting") && !d->connected)
			d->pending[0] = '\0';
		else if (!strcmp(d->pending, "forgetting") && !bluetooth_find_device(d->address))
			d->pending[0] = '\0';
	}
}

void bluetooth_set_pending(const char *address, const char *action)
{
	struct bt_device *d = bluetooth_find_device(address);
	if (!d)
		return;
	if (action && *action)
		dock_copy(d->pending, action, sizeof(d->pending));
	else
		d->pending[0] = '\0';
}

/* ---------- publish ---------- */

static char *build_tooltip(void)
{
	if (!bluetooth.adapter_present)
		return dock_format("No Bluetooth adapter\n\ntamlinux.bluetooth v%s",
			BLUETOOTH_VERSION);
	if (!bluetooth.powered)
		return dock_format("Bluetooth off\n\ntamlinux.bluetooth v%s",
			BLUETOOTH_VERSION);
	dock_text *out = dock_text_new("Bluetooth on");
	if (bluetooth.devices) {
		for (size_t i = 0; i < bluetooth.devices->len; i++) {
			struct bt_device *d = (bluetooth.devices)->data[i];
			if (!d->connected || !bluetooth_has_human_name(d->name))
				continue;
			dock_text_printf(out, "\n%s", d->name);
			if (d->battery_available)
				dock_text_printf(out, " · %d%%", d->battery_percent);
		}
	}
	dock_text_printf(out, "\n\ntamlinux.bluetooth v%s", BLUETOOTH_VERSION);
	return dock_text_take(out);
}

void bluetooth_publish(void)
{
	dock_copy(bluetooth.glyph_buf,
		bluetooth_icon(bluetooth.adapter_present, bluetooth.powered, bluetooth_connected_count() > 0),
		sizeof(bluetooth.glyph_buf));
	free(bluetooth.tooltip);
	bluetooth.tooltip = build_tooltip();
	if (bluetooth.changed_cb)
		bluetooth.changed_cb();
}

/* ---------- closed-env spawn ---------- */

char **bluetooth_closed_env_argv(void)
{
	static const char *const keys[] = {
		"HOME", "LC_ALL", "LANG", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
		"XDG_STATE_HOME", "XDG_CACHE_HOME", "DBUS_SYSTEM_BUS_ADDRESS",
		"DBUS_SESSION_BUS_ADDRESS", NULL
	};
	return dock_closed_env(keys);
}

static void bump_spawn(void)
{
	if (!bluetooth.spawn_count_env)
		return;
	const char *cur = getenv(bluetooth.spawn_count_env);
	int n = cur ? atoi(cur) : 0;
	DOCK_OWNED(char) *next = dock_format("%d", n + 1);
	setenv(bluetooth.spawn_count_env, next, true);
}

void bluetooth_clear_job(enum job_kind kind)
{
	DOCK_CLEAR(&bluetooth.jobs[kind], tam_exec_finish);
}

bool bluetooth_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms)
{
	if (bluetooth.jobs[kind] || bluetooth.offline)
		return false;
	bump_spawn();
	DOCK_OWNED(string_list) env = bluetooth_closed_env_argv();
	dock_list *argv = dock_list_new(NULL);
	for (size_t i = 0; env[i]; i++)
		dock_list_add(argv, env[i]);
	for (size_t i = 0; argv_tail[i]; i++)
		dock_list_add(argv, (char *)argv_tail[i]);
	dock_list_add(argv, NULL);
	tam_exec_opts_t opts = {
		.timeout_ms = timeout_ms,
		.max_output = OUTPUT_LIMIT
	};
	bluetooth.jobs[kind] = tam_exec_start(atom_main_loop(), (const char *const *)argv->data,
		&opts, done, data);
	dock_list_free(argv);
	return bluetooth.jobs[kind] != NULL;
}

/* ---------- parsers ---------- */

bool bluetooth_load_fixture(void)
{
	const char *path = getenv("TAMLINUX_BLUETOOTH_FIXTURE");
	if (!path || !*path)
		return false;
	tam_jtree *doc = tam_jtree_read_file(path, OUTPUT_LIMIT, TAM_JTREE_OBJECT, NULL);
	if (!doc)
		return false;
	bluetooth.adapter_present = tam_jtree_get_boolean(tam_jtree_object_get(doc, "adapter_present"));
	tam_jtree *ap = tam_jtree_object_get(doc, "adapter_present");
	if (!ap && tam_jtree_object_get(doc, "adapter"))
		bluetooth.adapter_present = true;
	bluetooth.powered = tam_jtree_get_boolean(tam_jtree_object_get(doc, "powered"));
	bluetooth.discovering = tam_jtree_get_boolean(tam_jtree_object_get(doc, "discovering"));
	dock_copy(bluetooth.adapter_address, tam_jtree_str(doc, "adapter", ""), sizeof(bluetooth.adapter_address));
	if (bluetooth.adapter_address[0])
		bluetooth.adapter_present = true;
	clear_devices();
	if (!bluetooth.devices)
		bluetooth.devices = dock_list_new(bluetooth_free_device);
	tam_jtree *list = tam_jtree_object_get(doc, "devices");
	if (tam_jtree_is_type(list, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(list);
		for (size_t i = 0; i < n && i < DEVICE_LIMIT; i++) {
			tam_jtree *row = tam_jtree_array_get_idx(list, i);
			if (!tam_jtree_is_type(row, TAM_JTREE_OBJECT))
				continue;
			const char *addr = tam_jtree_str(row, "address", "");
			if (!bluetooth_valid_address(addr))
				continue;
			struct bt_device *dev = calloc(1, sizeof(struct bt_device));
			dock_copy(dev->address, addr, sizeof(dev->address));
			dock_copy(dev->name, tam_jtree_str(row, "name", ""), sizeof(dev->name));
			dev->connected = tam_jtree_get_boolean(tam_jtree_object_get(row, "connected"));
			dev->paired = tam_jtree_get_boolean(tam_jtree_object_get(row, "paired"));
			dev->trusted = tam_jtree_get_boolean(tam_jtree_object_get(row, "trusted"));
			tam_jtree *bat = tam_jtree_object_get(row, "battery");
			if (bat && (tam_jtree_is_type(bat, TAM_JTREE_INT) ||
				    tam_jtree_is_type(bat, TAM_JTREE_DOUBLE))) {
				dev->battery_available = true;
				dev->battery_percent = (int)tam_jtree_get_double(bat);
			}
			dock_list_add(bluetooth.devices, dev);
		}
		dock_list_sort(bluetooth.devices, cmp_device_label);
	}
	tam_jtree_put(doc);
	bluetooth_publish();
	return true;
}

/* ---------- live helpers ---------- */

static bool interface_props(DBusMessageIter interfaces, const char *name,
	DBusMessageIter *props)
{
	DBusMessageIter entry;
	for (; dock_bus_child(&interfaces, DBUS_TYPE_DICT_ENTRY, &entry);
	     dbus_message_iter_next(&interfaces)) {
		const char *iface = dock_bus_string(&entry);
		if (iface && !strcmp(iface, name) && dbus_message_iter_next(&entry))
			return dock_bus_child(&entry, DBUS_TYPE_ARRAY, props);
	}
	return false;
}

static const char *bluez_string(DBusMessageIter props, const char *name)
{
	DBusMessageIter value;
	const char *text = dock_bus_dict(props, name, &value) ? dock_bus_string(&value) : NULL;
	return text ? text : "";
}

static void status_reply(enum tam_dbus_status result, DBusMessage *message, void *data)
{
	(void)data;
	bluetooth.snapshot = 0;
	DBusMessageIter args, rows, row, interfaces, props;
	if (result != TAM_DBUS_OK || !dbus_message_iter_init(message, &args) ||
	    !dock_bus_child(&args, DBUS_TYPE_ARRAY, &rows))
		goto finish;
	const char *selected = NULL;
	bool selected_on = false;
	for (DBusMessageIter iter = rows; dock_bus_child(&iter, DBUS_TYPE_DICT_ENTRY, &row);
	     dbus_message_iter_next(&iter)) {
		const char *path = dock_bus_string(&row);
		if (!path || strlen(path) >= sizeof bluetooth.adapter_path || !dbus_message_iter_next(&row) ||
		    !dock_bus_child(&row, DBUS_TYPE_ARRAY, &interfaces) ||
		    !interface_props(interfaces, BLUEZ_ADAPTER, &props))
			continue;
		bool on = dock_bus_property(props, "Powered", false);
		if (selected && (selected_on != on ? selected_on : strcmp(path, selected) >= 0))
			continue;
		selected = path;
		selected_on = on;
		bluetooth.discovering = dock_bus_property(props, "Discovering", false);
		bluetooth.pairable = dock_bus_property(props, "Pairable", false);
		dock_copy(bluetooth.adapter_address, bluez_string(props, "Address"), sizeof bluetooth.adapter_address);
	}
	bluetooth.adapter_present = selected != NULL;
	bluetooth.powered = selected_on;
	dock_copy(bluetooth.adapter_path, selected ? selected : "", sizeof bluetooth.adapter_path);
	if (!selected) {
		bluetooth.adapter_address[0] = 0;
		bluetooth.discovering = bluetooth.pairable = false;
	}
	dock_list *next = dock_list_new(bluetooth_free_device);
	for (; selected && next->len < DEVICE_LIMIT && dock_bus_child(&rows, DBUS_TYPE_DICT_ENTRY, &row);
	     dbus_message_iter_next(&rows)) {
		const char *path = dock_bus_string(&row);
		if (!path || strlen(path) >= sizeof ((struct bt_device *)0)->path ||
		    !dbus_message_iter_next(&row) || !dock_bus_child(&row, DBUS_TYPE_ARRAY, &interfaces) ||
		    !interface_props(interfaces, BLUEZ_DEVICE, &props) ||
		    strcmp(bluez_string(props, "Adapter"), selected))
			continue;
		const char *address = bluez_string(props, "Address");
		if (!bluetooth_valid_address(address))
			continue;
		struct bt_device *device = calloc(1, sizeof(struct bt_device));
		dock_copy(device->address, address, sizeof device->address);
		dock_copy(device->path, path, sizeof device->path);
		dock_copy(device->name, bluez_string(props, "Alias"), sizeof device->name);
		if (!device->name[0])
			dock_copy(device->name, bluez_string(props, "Name"), sizeof device->name);
		device->connected = dock_bus_property(props, "Connected", false);
		device->paired = dock_bus_property(props, "Paired", false);
		device->trusted = dock_bus_property(props, "Trusted", false);
		DBusMessageIter value;
		if (interface_props(interfaces, BLUEZ_BATTERY, &props) &&
		    dock_bus_dict(props, "Percentage", &value) &&
		    dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BYTE) {
			unsigned char percent;
			dbus_message_iter_get_basic(&value, &percent);
			device->battery_available = percent <= 100;
			device->battery_percent = percent;
		}
		const struct bt_device *old = bluetooth_find_device(address);
		if (old)
			dock_copy(device->pending, old->pending, sizeof device->pending);
		dock_list_add(next, device);
	}
	DOCK_CLEAR(&bluetooth.devices, dock_list_free);
	bluetooth.devices = next;
	dock_list_sort(bluetooth.devices, cmp_device_label);
	bluetooth_sync_pending();
	bluetooth_publish();
	if (bluetooth.open_panel)
		bluetooth_render_panel();
finish:
	if (bluetooth.snapshot_dirty)
		bluetooth_poll_status();
}

void bluetooth_poll_status(void)
{
	if (bluetooth.offline || !bluetooth.enabled || !bluetooth.bluez_owner)
		return;
	if (bluetooth.snapshot) {
		bluetooth.snapshot_dirty = true;
		return;
	}
	bluetooth.snapshot_dirty = false;
	bluetooth.snapshot = dock_bus_send(bluetooth.bluez.bus, dbus_message_new_method_call(bluetooth.bluez_owner,
		"/", OBJECT_MANAGER, "GetManagedObjects"), bluetooth.bluez_owner,
		"a{oa{sa{sv}}}", 3000, status_reply, NULL);
}

static void bluez_changed(DBusMessage *message, void *data)
{
	(void)data;
	if (!dbus_message_has_interface(message, OBJECT_MANAGER) ||
	    dbus_message_has_member(message, "InterfacesAdded") ||
	    dbus_message_has_member(message, "InterfacesRemoved"))
		bluetooth_poll_status();
}

void bluetooth_on_bluez_owner(const char *owner, void *data)
{
	(void)data;
	tam_dbus_cancel(bluetooth.bluez.bus, bluetooth.snapshot);
	tam_dbus_cancel(bluetooth.bluez.bus, bluetooth.changes);
	tam_dbus_cancel(bluetooth.bluez.bus, bluetooth.objects);
	tam_dbus_cancel(bluetooth.bluez.bus, bluetooth.device_call);
	tam_dbus_cancel(bluetooth.bluez.bus, bluetooth.scan_call);
	bluetooth.snapshot = bluetooth.changes = bluetooth.objects = bluetooth.device_call = bluetooth.scan_call = 0;
	bluetooth.scan_started = bluetooth.changed_pairable = false;
	bluetooth.scan_adapter[0] = bluetooth.adapter_path[0] = bluetooth.adapter_address[0] = 0;
	bluetooth.adapter_present = bluetooth.powered = bluetooth.discovering = bluetooth.pairable = false;
	clear_devices();
	free(bluetooth.bluez_owner);
	bluetooth.bluez_owner = *owner ? strdup(owner) : NULL;
	if (bluetooth.bluez_owner) {
		bluetooth.changes = tam_dbus_subscribe(bluetooth.bluez.bus, bluetooth.bluez_owner, NULL,
			DOCK_PROPERTIES, "PropertiesChanged", NULL, bluez_changed, NULL);
		bluetooth.objects = tam_dbus_subscribe(bluetooth.bluez.bus, bluetooth.bluez_owner, "/", OBJECT_MANAGER,
			NULL, NULL, bluez_changed, NULL);
		bluetooth_poll_status();
	}
	bluetooth_publish();
	if (bluetooth.open_panel)
		bluetooth_render_panel();
}

void bluetooth_action_done(tam_exec_result_t *res, void *data)
{
	(void)res;
	(void)data;
	bluetooth_clear_job(JOB_ACTION);
	bluetooth_refresh();
}

enum discovery_step { SET_PAIRABLE, START_SCAN, STOP_SCAN, RESTORE_PAIRABLE };

static void reconcile_discovery(void);

static void discovery_reply(enum tam_dbus_status result, DBusMessage *reply, void *data)
{
	(void)reply;
	enum discovery_step step = (enum discovery_step)(intptr_t)data;
	bluetooth.scan_call = 0;
	if (result == TAM_DBUS_DISCONNECTED)
		return;
	if (step == SET_PAIRABLE && result != TAM_DBUS_OK && result != TAM_DBUS_TIMEOUT)
		bluetooth.changed_pairable = false;
	if (step == START_SCAN && result != TAM_DBUS_OK && result != TAM_DBUS_TIMEOUT)
		bluetooth.scan_started = false;
	bluetooth_poll_status();
	/* A timeout may have taken effect remotely. The cleanup path handles
	 * either outcome, and the panel timer bounds retries on a failed start. */
	if (!bluetooth.scan_wanted || (step == SET_PAIRABLE && bluetooth.changed_pairable))
		reconcile_discovery();
}

static void reconcile_discovery(void)
{
	if (bluetooth.scan_call || !bluetooth.bluez_owner)
		return;
	DBusMessage *call = NULL;
	enum discovery_step step;
	if (bluetooth.scan_wanted) {
		if (!bluetooth.powered || bluetooth.scan_started || !bluetooth.adapter_path[0])
			return;
		if (!bluetooth.scan_adapter[0])
			dock_copy(bluetooth.scan_adapter, bluetooth.adapter_path, sizeof bluetooth.scan_adapter);
		if (!bluetooth.pairable && !bluetooth.changed_pairable) {
			dbus_bool_t yes = TRUE;
			step = SET_PAIRABLE;
			call = dock_bus_set(bluetooth.bluez_owner, bluetooth.scan_adapter, BLUEZ_ADAPTER,
				"Pairable", "b", &yes);
		} else {
			step = START_SCAN;
			call = dbus_message_new_method_call(bluetooth.bluez_owner, bluetooth.scan_adapter,
				BLUEZ_ADAPTER, "StartDiscovery");
		}
	} else if (bluetooth.scan_started) {
		step = STOP_SCAN;
		bluetooth.scan_started = false;
		call = dbus_message_new_method_call(bluetooth.bluez_owner, bluetooth.scan_adapter,
			BLUEZ_ADAPTER, "StopDiscovery");
	} else if (bluetooth.changed_pairable) {
		step = RESTORE_PAIRABLE;
		bluetooth.changed_pairable = false;
		dbus_bool_t no = FALSE;
		call = dock_bus_set(bluetooth.bluez_owner, bluetooth.scan_adapter, BLUEZ_ADAPTER,
			"Pairable", "b", &no);
	} else {
		bluetooth.scan_adapter[0] = 0;
		return;
	}
	bluetooth.scan_call = dock_bus_send(bluetooth.bluez.bus, call, bluetooth.bluez_owner, "", 3000,
		discovery_reply, (void *)(intptr_t)step);
	if (bluetooth.scan_call && step == SET_PAIRABLE)
		bluetooth.changed_pairable = true;
	if (bluetooth.scan_call && step == START_SCAN)
		bluetooth.scan_started = true;
	if (!bluetooth.scan_call && step == STOP_SCAN)
		reconcile_discovery();
}

void bluetooth_start_discovery(void)
{
	if (bluetooth.offline || !bluetooth.enabled || !bluetooth.open_panel || !bluetooth.adapter_present || !bluetooth.powered)
		return;
	bluetooth.open_panel->owes_discovery_stop = true;
	bluetooth.scan_wanted = true;
	reconcile_discovery();
}

void bluetooth_stop_discovery(void)
{
	bluetooth.scan_wanted = false;
	reconcile_discovery();
}

void bluetooth_stop_bluez(void)
{
	if (bluetooth.bluez_owner && bluetooth.changed_pairable && bluetooth.scan_adapter[0]) {
		dbus_bool_t no = FALSE;
		dock_bus_send(bluetooth.bluez.bus, dock_bus_set(bluetooth.bluez_owner, bluetooth.scan_adapter,
			BLUEZ_ADAPTER, "Pairable", "b", &no), bluetooth.bluez_owner, "", 3000, NULL, NULL);
	}
	dock_bus_stop(&bluetooth.bluez);
	free(bluetooth.bluez_owner);
	bluetooth.bluez_owner = NULL;
	bluetooth.snapshot = bluetooth.changes = bluetooth.objects = bluetooth.device_call = bluetooth.scan_call = 0;
	bluetooth.scan_wanted = bluetooth.scan_started = bluetooth.changed_pairable = false;
	bluetooth.scan_adapter[0] = 0;
}

bool bluetooth_status_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.enabled)
		return false;
	if (bluetooth.offline) {
		bluetooth_load_fixture();
		return true;
	}
	bluetooth_poll_status();
	return true;
}

bool bluetooth_panel_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.open_panel)
		return false;
	if (bluetooth.offline) {
		bluetooth_load_fixture();
		bluetooth_render_panel();
		return true;
	}
	bluetooth_poll_status();
	return true;
}

bool bluetooth_discovery_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.open_panel)
		return false;
	if (bluetooth.offline || !bluetooth.adapter_present || !bluetooth.powered)
		return true;
	bluetooth_start_discovery();
	return true;
}

bool bluetooth_phrase_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.open_panel)
		return false;
	bluetooth.open_panel->phrase_index++;
	if (bluetooth.open_panel->phrase_label && bluetooth.adapter_present && bluetooth.powered) {
		DOCK_OWNED(char) *phrase = dock_duplicate(
			phrases[bluetooth.open_panel->phrase_index % TAM_ARRAY_LEN(phrases)]);
		for (char *p = phrase; *p; p++)
			*p = (char)ascii_upper(*p);
		atom_label_text_set(bluetooth.open_panel->phrase_label, phrase);
	}
	return true;
}

bool bluetooth_pending_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.open_panel)
		return false;
	if (bluetooth.devices) {
		for (size_t i = 0; i < bluetooth.devices->len; i++) {
			struct bt_device *d = (bluetooth.devices)->data[i];
			d->pending[0] = '\0';
		}
	}
	if (bluetooth.open_panel)
		bluetooth_render_panel();
	return false;
}

/* ---------- audio handoff ---------- */

static void audio_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	bluetooth_clear_job(JOB_AUDIO);
	if (!bluetooth.open_panel || !bluetooth.open_panel->audio_address[0])
		return;
	if (!res || !res->stdout_buf || res->exit_code != 0) {
		bluetooth.open_panel->audio_attempts++;
		return;
	}
	DOCK_OWNED(char) *raw = strndup(res->stdout_buf, res->stdout_len);
	DOCK_OWNED(string_list) lines = dock_split(raw, "\n", -1);
	for (size_t i = 0; lines[i]; i++) {
		if (!*lines[i])
			continue;
		DOCK_OWNED(string_list) parts = dock_split(lines[i], "\t", 3);
		if (!parts[0] || !parts[1])
			continue;
		bool match = bluetooth_address_in_text(parts[1], bluetooth.open_panel->audio_address);
		if (!match && bluetooth.open_panel->audio_name[0])
			match = strstr(parts[1], bluetooth.open_panel->audio_name) != NULL ||
				(parts[2] && strstr(parts[2], bluetooth.open_panel->audio_name));
		if (!match)
			continue;
		DOCK_OWNED(char) *helper = dock_tam_helper("tam-audio-output-set-default");
		const char *argv[] = {
			helper ? helper : "tam-audio-output-set-default",
			parts[0], parts[1], NULL
		};
		tam_spawn_detached(argv);
		bluetooth.open_panel->audio_address[0] = '\0';
		bluetooth.open_panel->audio_name[0] = '\0';
		if (bluetooth.open_panel->audio_timer) {
			atom_loop_timer_cancel(atom_main_loop(), bluetooth.open_panel->audio_timer);
			bluetooth.open_panel->audio_timer = 0;
		}
		return;
	}
	bluetooth.open_panel->audio_attempts++;
}

static void poll_audio_sink(void)
{
	if (!bluetooth.open_panel || !bluetooth.open_panel->audio_address[0] || bluetooth.offline)
		return;
	static const char *script =
		"pactl list sinks 2>/dev/null | awk '"
		"/^Sink #/{id=$2; sub(/^#/,\"\",id); name=\"\"; desc=\"\"} "
		"/Name:/{name=$2} "
		"/Description:/{desc=substr($0,index($0,$2))} "
		"/device.string|bluez|api.bluez5.address|device.description/{ "
		"  print id \"\\t\" name \"\\t\" desc \" \" $0 "
		"}'";
	const char *argv[] = { "/bin/sh", "-c", script, NULL };
	bluetooth_start_helper(JOB_AUDIO, argv, audio_done, NULL, 4000);
}

static bool audio_tick(void *unused)
{
	(void)unused;
	if (!bluetooth.open_panel || !bluetooth.open_panel->audio_address[0])
		return false;
	if (bluetooth.open_panel->audio_attempts >= AUDIO_RETRY_MAX) {
		bluetooth.open_panel->audio_address[0] = '\0';
		return false;
	}
	poll_audio_sink();
	return true;
}

void bluetooth_schedule_audio_switch(const struct bt_device *dev)
{
	if (!bluetooth.open_panel || !dev || bluetooth.offline)
		return;
	dock_copy(bluetooth.open_panel->audio_address, dev->address, sizeof(bluetooth.open_panel->audio_address));
	dock_copy(bluetooth.open_panel->audio_name, bluetooth_device_label(dev), sizeof(bluetooth.open_panel->audio_name));
	bluetooth.open_panel->audio_attempts = 0;
	if (bluetooth.open_panel->audio_timer)
		atom_loop_timer_cancel(atom_main_loop(), bluetooth.open_panel->audio_timer);
	bluetooth.open_panel->audio_timer = atom_loop_timer(atom_main_loop(), AUDIO_RETRY_MS,
		audio_tick, NULL);
	poll_audio_sink();
}
