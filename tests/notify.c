/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What a notification may show and run, and what a click on a toast does.
 * No bus and no display: messages go straight to the method handler. */
#include "../src/notify-toast.c"
#include "../src/notify-server.c"

#include <assert.h>

static unsigned shown, hidden;
static void count_show(struct notify_item *item) { (void)item; shown++; }
static void count_hide(struct notify_item *item) { (void)item; hidden++; }
static unsigned changes;
static void count_change(void) { changes++; }
static const struct notify_view counter = { count_show, count_hide };

/* menu-control.c is not linked. */
void dock_compositor_focused_output(char output_name[64]) { output_name[0] = 0; }

static void hint(DBusMessageIter *hints, const char *key, int type, const void *value)
{
	const char signature[] = { (char)type, 0 };
	DBusMessageIter pair, variant;
	assert(dbus_message_iter_open_container(hints, DBUS_TYPE_DICT_ENTRY, NULL, &pair));
	assert(dbus_message_iter_append_basic(&pair, DBUS_TYPE_STRING, &key));
	assert(dbus_message_iter_open_container(&pair, DBUS_TYPE_VARIANT, signature, &variant));
	assert(dbus_message_iter_append_basic(&variant, type, value));
	assert(dbus_message_iter_close_container(&pair, &variant));
	assert(dbus_message_iter_close_container(hints, &pair));
}

/* Returns the id the item got, from the newest live item. */
static const char *sender = "test";
static dbus_uint32_t replacing;
static dbus_bool_t transient;

static uint32_t post(const char *summary, unsigned char urgency, const char *exec)
{
	const char *app = sender, *icon = "", *body = "", *key = "open", *label = "Open";
	dbus_uint32_t replaces = replacing, serial = 1;
	dbus_int32_t timeout = 0;
	DBusMessage *call = dbus_message_new_method_call(NAME, PATH, NAME, "Notify");
	DBusMessageIter args, list;
	dbus_message_set_serial(call, serial);
	dbus_message_iter_init_append(call, &args);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &app);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &replaces);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &icon);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &summary);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &body);
	dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "s", &list);
	dbus_message_iter_append_basic(&list, DBUS_TYPE_STRING, &key);
	dbus_message_iter_append_basic(&list, DBUS_TYPE_STRING, &label);
	dbus_message_iter_close_container(&args, &list);
	dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &list);
	hint(&list, "urgency", DBUS_TYPE_BYTE, &urgency);
	if (transient)
		hint(&list, "transient", DBUS_TYPE_BOOLEAN, &transient);
	if (exec)
		hint(&list, "tamlinux-exec-argv", DBUS_TYPE_STRING, &exec);
	dbus_message_iter_close_container(&args, &list);
	dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &timeout);
	assert(on_method(call, NULL));
	dbus_message_unref(call);
	return live_count ? live[live_count - 1]->id : 0;
}

static void test_text(void)
{
	static const struct { const char *in, *out; size_t limit; int lines; } cases[] = {
		{ "plain", "plain", 10, 1 },
		{ "a\nb\nc", "a\nb c", 10, 2 },
		{ "\n\n a\tb \n", "a b", 10, 3 },
		{ "\x1b[31mred", "[31mred", 20, 1 },
		{ "a\xe2\x80\xae" "b", "ab", 10, 1 },
		{ "<b>x</b>", "<b>x</b>", 20, 1 },
		{ "éééé", "éé…", 2, 1 },
	};
	for (size_t i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autofree char *got = clean(cases[i].in, cases[i].limit, cases[i].lines);
		if (strcmp(got, cases[i].out)) {
			fprintf(stderr, "case %zu: \"%s\"\n", i, got);
			abort();
		}
	}
}

static void test_exec_words(void)
{
	char **words = exec_words("[\"printf\",\"$(id); a b\",\"\"]");
	assert(words && !strcmp(words[1], "$(id); a b") && !*words[2] && !words[3]);
	g_strfreev(words);
	const char *bad[] = { "", "[]", "\"ls\"", "[\"\"]", "[\"ls\",1]", "[\"ls\",\"a\\u0000b\"]", "[" };
	for (size_t i = 0; i < G_N_ELEMENTS(bad); i++)
		assert(!exec_words(bad[i]));
}

/* The marker's size counts how many times the command ran. */
static size_t runs(const char *path, size_t want)
{
	gsize size = 0;
	for (int i = 0; i < 100; i++) {
		g_autofree char *text = NULL;
		if (g_file_get_contents(path, &text, &size, NULL) && want && size >= want)
			break;
		if (!want && i == 10)
			break;
		g_usleep(20000);
	}
	return size;
}

static void test_clicks(void)
{
	g_autofree char *dir = g_dir_make_tmp("tam-notify-XXXXXX", NULL);
	g_autofree char *marker = g_build_filename(dir, "ran", NULL);
	g_autofree char *exec = g_strdup_printf(
		"[\"/bin/sh\",\"-c\",\"printf x >>\\\"$1\\\"\",\"sh\",\"%s\"]", marker);
	struct toast toast = { 0 };
	atom_widget *close = (atom_widget *)&shown, *body = (atom_widget *)&hidden;

	/* Dismissing runs nothing, from the button or the right button. */
	post("dismissed", NOTIFY_NORMAL, exec);
	toast.item = live[0];
	on_dismiss(NULL, &toast);
	atom_loop_iterate(atom_main_loop(), 0);
	assert(!live_count);
	post("right", NOTIFY_NORMAL, exec);
	toast.item = live[0];
	assert(on_press(body, 0, 0, ATOM_POINTER_RIGHT, &toast));
	atom_loop_iterate(atom_main_loop(), 0);
	assert(!live_count && runs(marker, 0) == 0);

	/* The window also reports a press on one of its buttons; ignore it. */
	post("clicked", NOTIFY_NORMAL, exec);
	toast.item = live[0];
	toast.buttons[0] = close;
	on_click(close, 0, 0, &toast);
	atom_loop_iterate(atom_main_loop(), 0);
	assert(live_count == 1);

	/* A double click runs the command once. */
	on_click(body, 0, 0, &toast);
	on_click(body, 0, 0, &toast);
	atom_loop_iterate(atom_main_loop(), 0);
	assert(!live_count);
	notify_invoke(last_id, NULL);
	assert(runs(marker, 1) == 1);
	assert(runs(marker, 0) == 1);

	/* A named action goes to the sender and does not run the command. */
	uint32_t id = post("action", NOTIFY_NORMAL, exec);
	assert(live[0]->action_count == 1 && !strcmp(live[0]->actions[0].label, "Open"));
	notify_invoke(id, "open");
	assert(!live_count && runs(marker, 0) == 1);
	unlink(marker);
	rmdir(dir);
}

static void test_limit(void)
{
	shown = hidden = 0;
	for (int i = 0; i < NOTIFY_LIVE_LIMIT; i++)
		post("critical", NOTIFY_CRITICAL, NULL);
	post("ordinary", NOTIFY_NORMAL, NULL);
	assert(live_count == NOTIFY_LIVE_LIMIT && shown == NOTIFY_LIVE_LIMIT && !hidden);
	uint32_t first = live[0]->id;
	post("critical", NOTIFY_CRITICAL, NULL);
	assert(live_count == NOTIFY_LIVE_LIMIT && hidden == 1 && live[0]->id != first);
	char reply[32];
	const char *all[] = { "dismissAll" };
	assert(notify_command(1, all, reply, sizeof(reply)) && !live_count && !strcmp(reply, "ok"));
}

static const char *command(const char *method, const char *arg)
{
	static char reply[32];
	const char *argv[] = { method, arg };
	assert(notify_command(arg ? 2 : 1, argv, reply, sizeof(reply)));
	return reply;
}

static void test_history(void)
{
	notify_history_clear();
	assert(!notify_history_count() && !notify_unseen());
	for (int i = 0; i < NOTIFY_HISTORY_LIMIT + 5; i++) {
		char text[16];
		snprintf(text, sizeof(text), "n%d", i);
		post(text, NOTIFY_NORMAL, NULL);
	}
	assert(notify_history_count() == NOTIFY_HISTORY_LIMIT);
	assert(!strcmp(notify_history_at(0)->summary, "n54"));
	assert(!strcmp(notify_history_at(NOTIFY_HISTORY_LIMIT - 1)->summary, "n5"));
	assert(!notify_history_at(NOTIFY_HISTORY_LIMIT));
	assert(notify_unseen() == NOTIFY_HISTORY_LIMIT);

	/* A replacement is one entry with the new text. */
	replacing = notify_history_at(3)->id;
	post("replaced", NOTIFY_NORMAL, NULL);
	replacing = 0;
	assert(notify_history_count() == NOTIFY_HISTORY_LIMIT);
	assert(!strcmp(notify_history_at(0)->summary, "replaced"));

	/* Dismissing counts as seen; opening the panel marks the rest. */
	size_t unseen = notify_unseen();
	command("dismissOne", NULL);
	assert(notify_unseen() == unseen - 1);
	unsigned before = changes;
	notify_mark_seen();
	assert(!notify_unseen() && changes == before + 1);
	notify_mark_seen();
	assert(changes == before + 1);

	transient = true;
	post("passing", NOTIFY_NORMAL, NULL);
	transient = false;
	assert(strcmp(notify_history_at(0)->summary, "passing"));
	command("dismissAll", NULL);
	notify_history_clear();
}

static void test_silence(void)
{
	assert(!strcmp(command("dndState", NULL), "off"));
	assert(!strcmp(command("toggleDnd", NULL), "on") && notify_silenced());
	shown = 0;
	post("held", NOTIFY_NORMAL, NULL);
	assert(!shown && !live_count && notify_history_count() == 1 && notify_unseen() == 1);
	post("critical", NOTIFY_CRITICAL, NULL);
	assert(shown == 1 && live_count == 1);
	/* Replacing a shown one with an ordinary one takes it down. */
	replacing = live[0]->id;
	post("calmer", NOTIFY_NORMAL, NULL);
	replacing = 0;
	assert(shown == 1 && !live_count);
	sender = "tamlinux-action";
	post("Notifications silenced", NOTIFY_LOW, NULL);
	sender = "test";
	assert(shown == 2 && live_count == 1);

	/* The state survives a restart; the history does not. */
	notify_stop();
	assert(!live_count && !notify_history_count());
	silenced = false;
	notify_start(&counter, count_change);
	assert(notify_silenced());
	assert(!strcmp(command("setDnd", "off"), "off") && !strcmp(command("isDnd", NULL), "off"));
	assert(!strcmp(command("setDnd", "maybe"), "unknown"));
	notify_stop();
	silenced = true;
	notify_start(&counter, count_change);
	assert(!notify_silenced());
}

/* A toast is tall enough for its wrapped text beside a glyph and above its
 * buttons, at whole and fractional scales. */
static void test_height(void)
{
	struct notify_item item = {
		.summary = "Screenshot saved to clipboard and file", .app = "test",
		.body = "The process tam-example stopped with signal 11 and left a core "
			"file. The process tam-example stopped with signal 11 and left a core file.",
		.glyph = "!", .actions = { { "a", "Open report" }, { "b", "Ignore" } },
	};
	assert(atom_init() == 0);
	struct atom_theme theme = *atom_theme_get();
	atom_theme_load_string(&theme, notify_toast_style);
	atom_theme_set(&theme);
	const unsigned scales[] = { 120, 150, 180, 240 };
	int without = 0;
	for (size_t with = 0; with < 2; with++) {
		item.action_count = with ? 2 : 0;
		for (size_t i = 0; i < G_N_ELEMENTS(scales); i++) {
			struct toast toast = { .item = &item };
			int height = natural_height(&toast, scales[i]);
			toast.window = atom_win_offscreen(TOAST_WIDTH, height, scales[i]);
			atom_style(toast.window, "dock-toast");
			assert(fill(&toast) && atom_win_render(toast.window));
			struct atom_rect text = atom_geometry(toast.text);
			int need = atom_widget_content_height(toast.text, text.w);
			int end = with ? atom_geometry(toast.buttons[1]).y :
				atom_geometry(toast.window).h;
			assert(text.h >= need && text.y + need <= end);
			atom_del(toast.window);
			if (!with && !i)
				without = height;
			if (with)
				assert(height > without);
		}
	}
	atom_shutdown();
}

int main(void)
{
	unsetenv("TAM_PANE_SOCKET");
	setenv("TAMLINUX_NOTIFICATIONS_OFFLINE", "1", 1);
	g_autofree char *home = g_dir_make_tmp("tam-notify-home-XXXXXX", NULL);
	setenv("HOME", home, 1);
	notify_start(&counter, count_change);
	assert(!notify_active());
	test_text();
	test_exec_words();
	test_clicks();
	test_limit();
	test_history();
	test_silence();
	test_height();
	notify_stop();
	const char *made[] = { "/.local/state/tamlinux/toggles", "/.local/state/tamlinux",
		"/.local/state", "/.local", "" };
	for (size_t i = 0; i < G_N_ELEMENTS(made); i++) {
		g_autofree char *dir = g_strconcat(home, made[i], NULL);
		assert(rmdir(dir) == 0);
	}
	puts("notify: ok");
	return 0;
}
