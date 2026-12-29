/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bluetooth-private.h"

/* ---------- actions ---------- */

static void free_addr(atom_widget *widget, void *data)
{
	(void)widget;
	free(data);
}

static void run_power(const char *on_off)
{
	if (bluetooth.offline) {
		if (bluetooth.adapter_present) {
			bluetooth.powered = !strcmp(on_off, "on");
			if (!bluetooth.powered)
				bluetooth.discovering = false;
			bluetooth_publish();
			if (bluetooth.open_panel)
				bluetooth_render_panel();
		}
		return;
	}
	DOCK_OWNED(char) *helper = dock_tam_helper("tam-bluetooth-power");
	const char *argv[] = { helper ? helper : "tam-bluetooth-power", on_off, NULL };
	bluetooth_start_helper(JOB_ACTION, argv, bluetooth_action_done, NULL, 8000);
}

void bluetooth_toggle_power(void)
{
	if (!bluetooth.adapter_present)
		return;
	run_power(bluetooth.powered ? "off" : "on");
}

static void toggle_power_clicked(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	bluetooth_toggle_power();
}

enum device_step { PAIR, TRUST, CONNECT, DISCONNECT, REMOVE };

static bool send_device(enum device_step step);

static void device_reply(enum tam_dbus_status result, DBusMessage *reply, void *data)
{
	enum device_step step = (enum device_step)(intptr_t)data;
	bluetooth.device_call = 0;
	if (result == TAM_DBUS_DISCONNECTED)
		return;
	bool paired = result == TAM_DBUS_OK ||
		(reply && dbus_message_is_error(reply, "org.bluez.Error.AlreadyExists"));
	if (step == PAIR && paired && send_device(TRUST))
		return;
	if (step == TRUST && send_device(CONNECT))
		return;
	bluetooth_set_pending(bluetooth.target_address, NULL);
	bluetooth_poll_status();
	if (bluetooth.open_panel)
		bluetooth_render_panel();
}

static bool send_device(enum device_step step)
{
	if (!bluetooth.bluez_owner)
		return false;
	static const char *const methods[] = { "Pair", NULL, "Connect", "Disconnect", "RemoveDevice" };
	DBusMessage *call;
	const char *path = bluetooth.target_path;
	if (step == TRUST) {
		dbus_bool_t yes = TRUE;
		call = dock_bus_set(bluetooth.bluez_owner, path, BLUEZ_DEVICE, "Trusted", "b", &yes);
	} else if (step == REMOVE) {
		call = dbus_message_new_method_call(bluetooth.bluez_owner, bluetooth.adapter_path, BLUEZ_ADAPTER, methods[step]);
		if (call && !dbus_message_append_args(call, DBUS_TYPE_OBJECT_PATH,
		    &path, DBUS_TYPE_INVALID)) {
			dbus_message_unref(call);
			call = NULL;
		}
	} else {
		call = dbus_message_new_method_call(bluetooth.bluez_owner, path, BLUEZ_DEVICE, methods[step]);
	}
	bluetooth.device_call = dock_bus_send(bluetooth.bluez.bus, call, bluetooth.bluez_owner, "",
		step == PAIR || step == CONNECT ? 20000 : 5000, device_reply, (void *)(intptr_t)step);
	return bluetooth.device_call != 0;
}

static void run_device_action(const char *action, const char *address, const char *pending)
{
	if (!bluetooth_valid_address(address) || (!bluetooth.offline && (bluetooth.device_call || !bluetooth.bluez_owner)))
		return;
	char address_copy[32];
	dock_copy(address_copy, address, sizeof address_copy);
	address = address_copy;
	bluetooth_set_pending(address, pending);
	if (bluetooth.open_panel) {
		if (bluetooth.open_panel->pending_timer)
			atom_loop_timer_cancel(atom_main_loop(), bluetooth.open_panel->pending_timer);
		bluetooth.open_panel->pending_timer = atom_loop_timer(atom_main_loop(), PENDING_TIMEOUT_MS,
			bluetooth_pending_tick, NULL);
		bluetooth_render_panel();
	}
	if (bluetooth.offline) {
		struct bt_device *d = bluetooth_find_device(address);
		if (d) {
			if (!strcmp(action, "disconnect"))
				d->connected = false;
			else if (!strcmp(action, "connect") || !strcmp(action, "pair"))
				d->connected = true;
			else if (!strcmp(action, "forget")) {
				for (size_t i = 0; bluetooth.devices && i < bluetooth.devices->len; i++) {
					struct bt_device *x = (bluetooth.devices)->data[i];
					if (!dock_ascii_compare(x->address, address)) {
						dock_list_remove_at(bluetooth.devices, i);
						break;
					}
				}
			}
			d = bluetooth_find_device(address);
			if (d)
				d->pending[0] = '\0';
		}
		bluetooth_publish();
		if (bluetooth.open_panel)
			bluetooth_render_panel();
		return;
	}
	struct bt_device *device = bluetooth_find_device(address);
	if (!device || !device->path[0])
		return;
	dock_copy(bluetooth.target_path, device->path, sizeof bluetooth.target_path);
	dock_copy(bluetooth.target_address, address, sizeof bluetooth.target_address);
	enum device_step step = !strcmp(action, "pair") ? PAIR :
		!strcmp(action, "connect") ? TRUST :
		!strcmp(action, "disconnect") ? DISCONNECT : REMOVE;
	if (!send_device(step))
		bluetooth_set_pending(address, NULL);
	else if ((step == PAIR || step == TRUST) && bluetooth.open_panel)
		bluetooth_schedule_audio_switch(device);
}

static void device_activate(atom_widget *button, void *data)
{
	(void)button;
	char *address = data;
	struct bt_device *d = bluetooth_find_device(address);
	if (!d || d->pending[0])
		return;
	const char *section = bluetooth_section_for_device(d);
	if (!strcmp(section, "connected"))
		run_device_action("disconnect", address, "disconnecting");
	else if (!strcmp(section, "discovered"))
		run_device_action("pair", address, "connecting");
	else
		run_device_action("connect", address, "connecting");
}

static void device_forget(atom_widget *button, void *data)
{
	(void)button;
	char *address = data;
	struct bt_device *d = bluetooth_find_device(address);
	if (!d || d->pending[0])
		return;
	run_device_action("forget", address, "forgetting");
}

/* ---------- panel ---------- */

static void add_device_row(atom_widget *col, struct bt_device *dev, const char *section)
{
	if (!bluetooth_has_human_name(dev->name))
		return;
	atom_widget *row = atom_box_add(col, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	atom_widget *text = atom_box_add(row, ATOM_VERTICAL);
	atom_expand(text, 1, 0);
	atom_box_padding_set(text, 0);
	atom_box_spacing_set(text, 1);
	char *addr = dock_duplicate(dev->address);
	atom_widget *name = dock_button_add(text, bluetooth_device_label(dev), device_activate, addr);
	if (name) {
		atom_style(name, dev->connected ? "accent" : "flat");
		atom_on(name, ATOM_DESTROY, free_addr, addr);
		const char *tip = dev->connected ? "Disconnect" :
			(!strcmp(section, "discovered") ? "Pair" : "Connect");
		atom_tooltip_set(name, tip);
	} else {
		free(addr);
	}
	DOCK_OWNED(char) *status = bluetooth_device_status_text(dev, section);
	if (status && *status) {
		atom_widget *sl = atom_label_add(text, status);
		atom_style(sl, "muted");
	}
	if (bluetooth_forget_available(section)) {
		char *forget_addr = dock_duplicate(dev->address);
		atom_widget *fg = dock_button_add(row, "\xf3\xb0\x85\x99", device_forget, forget_addr);
		if (fg) {
			atom_tooltip_set(fg, "Forget device");
			atom_on(fg, ATOM_DESTROY, free_addr, forget_addr);
		} else {
			free(forget_addr);
		}
	}
}

void bluetooth_render_panel(void)
{
	if (!bluetooth.open_panel)
		return;
	atom_del(bluetooth.open_panel->content);
	bluetooth.open_panel->content = atom_box_add(bluetooth.open_panel->root, ATOM_VERTICAL);
	if (!bluetooth.open_panel->content)
		return;
	atom_expand(bluetooth.open_panel->content, 1, 1);
	atom_box_padding_set(bluetooth.open_panel->content, 0);
	atom_box_spacing_set(bluetooth.open_panel->content, 8);
	atom_widget *scroller = atom_scroller_add(bluetooth.open_panel->content);
	if (!scroller)
		return;
	atom_expand(scroller, 1, 1);
	atom_scroller_keyboard_set(scroller, true);
	atom_widget *col = atom_box_add(scroller, ATOM_VERTICAL);
	if (!col)
		return;
	atom_box_padding_set(col, 4);
	atom_box_spacing_set(col, 8);
	atom_min_size(col, 380, 0);

	/* Hero */
	atom_widget *hero = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(hero, 0);
	atom_box_spacing_set(hero, 12);
	const char *icon = bluetooth_icon(bluetooth.adapter_present, bluetooth.powered, bluetooth_connected_count() > 0);
	atom_widget *icon_l = atom_label_add(hero, icon && *icon ? icon : BLUETOOTH_GLYPH_OFF);
	atom_style(icon_l, bluetooth.powered ? "title" : "muted");
	atom_widget *hero_text = atom_box_add(hero, ATOM_VERTICAL);
	atom_expand(hero_text, 1, 0);
	atom_box_padding_set(hero_text, 0);
	atom_box_spacing_set(hero_text, 2);
	atom_widget *title = atom_label_add(hero_text, "Bluetooth");
	atom_style(title, "title");
	DOCK_OWNED(char) *meta = dock_duplicate(bluetooth_hero_status_text(bluetooth.adapter_present, bluetooth.powered,
		bluetooth.open_panel->phrase_index));
	for (char *p = meta; *p; p++)
		*p = (char)ascii_upper(*p);
	bluetooth.open_panel->phrase_label = atom_label_add(hero_text, meta);
	atom_style(bluetooth.open_panel->phrase_label, "muted");
	if (bluetooth.adapter_present) {
		atom_widget *tog = dock_button_add(hero,
			bluetooth.powered ? "Bluetooth on" : "Bluetooth off",
			toggle_power_clicked, NULL);
		if (tog)
			atom_tooltip_set(tog, bluetooth.powered ? "Turn Bluetooth off" : "Turn Bluetooth on");
	}

	atom_separator_add(col);

	bool any = false;
	if (bluetooth.devices) {
		/* Connected */
		bool showed_connected = false;
		for (size_t i = 0; i < bluetooth.devices->len; i++) {
			struct bt_device *d = (bluetooth.devices)->data[i];
			if (!d->connected || !bluetooth_has_human_name(d->name))
				continue;
			if (!showed_connected) {
				atom_widget *h = atom_label_add(col, "CONNECTED");
				atom_style(h, "heading");
				showed_connected = true;
				any = true;
			}
			add_device_row(col, d, "connected");
		}
		if (showed_connected)
			atom_separator_add(col);

		/* Known then discovered (discovered only while scanning) */
		bool showed_known = false;
		bool showed_disc = false;
		for (size_t i = 0; i < bluetooth.devices->len; i++) {
			struct bt_device *d = (bluetooth.devices)->data[i];
			if (d->connected || !bluetooth_has_human_name(d->name))
				continue;
			const char *sec = bluetooth_section_for_device(d);
			if (!strcmp(sec, "discovered") && !bluetooth.discovering)
				continue;
			if (!strcmp(sec, "known") && !showed_known) {
				atom_widget *h = atom_label_add(col,
					bluetooth_scroll_section_title("known", true));
				atom_style(h, "heading");
				showed_known = true;
				any = true;
			} else if (!strcmp(sec, "discovered") && !showed_disc) {
				if (showed_known)
					atom_separator_add(col);
				atom_widget *h = atom_label_add(col,
					bluetooth_scroll_section_title("discovered", true));
				atom_style(h, "heading");
				showed_disc = true;
				any = true;
			}
			add_device_row(col, d, sec);
		}
	}

	if (!any) {
		const char *empty = !bluetooth.adapter_present ? "No Bluetooth adapter" :
			!bluetooth.powered ? "Turn Bluetooth on to scan" :
			"Scanning for devices…";
		atom_widget *msg = atom_label_add(col, empty);
		atom_style(msg, "muted");
	}

	atom_separator_add(col);
	atom_widget *ver = atom_label_add(col, "tamlinux.bluetooth v" BLUETOOTH_VERSION);
	atom_style(ver, "muted");
}

static void panel_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct panel_view *view = data;
	if (view->poll_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->poll_timer);
	if (view->phrase_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->phrase_timer);
	if (view->discovery_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->discovery_timer);
	if (view->pending_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->pending_timer);
	if (view->audio_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->audio_timer);
	bool owe = view->owes_discovery_stop;
	if (bluetooth.open_panel == view)
		bluetooth.open_panel = NULL;
	free(view);
	if (owe && !bluetooth.offline) {
		/* Bound stop attempts: scan off + pairable off a few times. */
		bluetooth_stop_discovery();
	}
}

bool bluetooth_panel(atom_widget *parent, void (*close_cb)(void))
{
	if (!parent) {
		if (bluetooth.open_panel)
			bluetooth_render_panel();
		return bluetooth.open_panel != NULL;
	}
	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root)
		return false;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 0);
	struct panel_view *view = calloc(1, sizeof(struct panel_view));
	view->root = root;
	view->close_cb = close_cb;
	if (atom_on(root, ATOM_DESTROY, panel_destroyed, view) != 0) {
		free(view);
		atom_del(root);
		return false;
	}
	bluetooth.open_panel = view;
	if (bluetooth.offline)
		bluetooth_load_fixture();
	else {
		bluetooth_poll_status();
		if (bluetooth.adapter_present && bluetooth.powered)
			bluetooth_start_discovery();
	}
	bluetooth_render_panel();
	view->poll_timer = atom_loop_timer(atom_main_loop(), PANEL_POLL_MS, bluetooth_panel_tick, NULL);
	view->phrase_timer = atom_loop_timer(atom_main_loop(), PHRASE_MS, bluetooth_phrase_tick, NULL);
	view->discovery_timer = atom_loop_timer(atom_main_loop(), DISCOVERY_RETRY_MS,
		bluetooth_discovery_tick, NULL);
	return true;
}

/* ---------- public API ---------- */

void bluetooth_refresh(void)
{
	if (bluetooth.offline)
		bluetooth_load_fixture();
	else
		bluetooth_poll_status();
	if (bluetooth.open_panel)
		bluetooth_render_panel();
}

bool bluetooth_visible(void)
{
	return bluetooth.adapter_present;
}

const char *bluetooth_label(void)
{
	if (!bluetooth.adapter_present)
		return "";
	if (!bluetooth.glyph_buf[0])
		dock_copy(bluetooth.glyph_buf, BLUETOOTH_GLYPH_OFF, sizeof(bluetooth.glyph_buf));
	return bluetooth.glyph_buf;
}

const char *bluetooth_tooltip(void)
{
	return bluetooth.tooltip ? bluetooth.tooltip :
		"No Bluetooth adapter\n\ntamlinux.bluetooth v" BLUETOOTH_VERSION;
}

void bluetooth_update(tam_jtree *settings, bool active)
{
	(void)settings;
	bool was = bluetooth.enabled;
	bluetooth.enabled = active;
	bluetooth.offline = dock_strcmp(getenv("TAMLINUX_BLUETOOTH_OFFLINE"), "1") == 0;
	if (!bluetooth.enabled || bluetooth.offline)
		bluetooth_stop_bluez();
	if (!bluetooth.enabled) {
		if (bluetooth.status_timer) {
			atom_loop_timer_cancel(atom_main_loop(), bluetooth.status_timer);
			bluetooth.status_timer = 0;
		}
		for (int i = 0; i <= JOB_LAST; i++)
			bluetooth_clear_job(i);
		return;
	}
	if (bluetooth.enabled && !bluetooth.offline)
		dock_bus_start(&bluetooth.bluez, DBUS_BUS_SYSTEM, "org.bluez", bluetooth_on_bluez_owner, NULL);
	if (!was) {
		if (bluetooth.offline) {
			bluetooth_load_fixture();
		} else {
			bluetooth_poll_status();
			if (!bluetooth.status_timer && atom_main_loop())
				bluetooth.status_timer = atom_loop_timer(atom_main_loop(), STATUS_POLL_MS,
					bluetooth_status_tick, NULL);
		}
	}
}

void bluetooth_start(void (*changed)(void))
{
	bluetooth.changed_cb = changed;
	bluetooth.offline = dock_strcmp(getenv("TAMLINUX_BLUETOOTH_OFFLINE"), "1") == 0;
	bluetooth.spawn_count_env = dock_duplicate(getenv("TAMLINUX_BLUETOOTH_SPAWN_COUNT"));
	bluetooth.adapter_present = false;
	bluetooth.powered = false;
	bluetooth.discovering = false;
	bluetooth.adapter_address[0] = '\0';
	dock_copy(bluetooth.glyph_buf, "", sizeof(bluetooth.glyph_buf));
	if (!bluetooth.devices)
		bluetooth.devices = dock_list_new(bluetooth_free_device);
	if (bluetooth.offline)
		bluetooth_load_fixture();
	else
		bluetooth_publish();
}

void bluetooth_stop(void)
{
	bluetooth_stop_bluez();
	if (bluetooth.status_timer) {
		atom_loop_timer_cancel(atom_main_loop(), bluetooth.status_timer);
		bluetooth.status_timer = 0;
	}
	for (int i = 0; i <= JOB_LAST; i++)
		bluetooth_clear_job(i);
	DOCK_CLEAR(&bluetooth.devices, dock_list_free);
	DOCK_CLEAR(&bluetooth.tooltip, free);
	DOCK_CLEAR(&bluetooth.spawn_count_env, free);
	bluetooth.changed_cb = NULL;
	bluetooth.enabled = false;
	bluetooth.open_panel = NULL;
	bluetooth.adapter_present = false;
	bluetooth.powered = false;
	bluetooth.discovering = false;
}
