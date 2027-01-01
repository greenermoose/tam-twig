/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <atom/atom.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void cancel(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	atom_quit(1);
}

static void choose(atom_widget *widget, void *data)
{
	(void)widget;
	const int *index = data;
	if (printf("%d\n", *index) < 0 || fflush(stdout) != 0)
		atom_quit(2);
	else
		atom_quit(0);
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
    .context = "Screen capture",
    .intro = "An app asked to see your screen. Choose what to share, or cancel.",
    .extra = rows, .count = sizeof rows / sizeof rows[0], .self_contained = true });
}

int main(int argc, char **argv)
{
	/* argv comes from the backend. Only a normal Wayland connection is
	 * permitted for this process, regardless of how it was started. */
	if (argc < 4 || argc > 259 || getenv("WAYLAND_SOCKET"))
		return 2;
	const char *question;
	const char *verb;
	if (!strcmp(argv[1], "share")) {
		question = "Choose what to share with";
		verb = "Share";
	} else if (!strcmp(argv[1], "screenshot")) {
		question = "Allow a screenshot for";
		verb = "Capture";
	} else if (!strcmp(argv[1], "color")) {
		question = "Allow a color selection for";
		verb = "Choose";
	} else {
		return 2;
	}
	if (atom_init() != 0)
		return 2;
	int result = 2;
	atom_widget *window = atom_win_add("Screen capture", "org.tamlinux.capture-picker", 480, 380);
	if (!window)
		goto done;
	atom_guide_bind(window, show_guide, window);
	atom_widget *outer = atom_box_add(window, ATOM_VERTICAL);
	if (!outer)
		goto done;
	atom_box_padding_set(outer, 12);
	atom_label_add(outer, question);
	atom_widget *app = atom_label_add(outer, argv[2][0] ? argv[2] : "this application");
	if (!app)
		goto done;
	atom_label_wrap_set(app, true);
	atom_widget *scroll = atom_scroller_add(outer);
	if (!scroll)
		goto done;
	atom_widget *options = atom_box_add(scroll, ATOM_VERTICAL);
	if (!options)
		goto done;
	int indices[256];
	for (int i = 0; i < argc - 3; ++i) {
		char text[256];
		snprintf(text, sizeof(text), "%s %.220s", verb, argv[i + 3]);
		atom_widget *button = atom_button_add(options, text);
		if (!button)
			goto done;
		indices[i] = i;
		atom_on(button, ATOM_CLICKED, choose, &indices[i]);
	}
	atom_widget *dismiss = atom_button_add(outer, "Cancel");
	if (!dismiss)
		goto done;
	atom_on(dismiss, ATOM_CLICKED, cancel, NULL);
	atom_on(window, ATOM_CLOSE, cancel, NULL);
	if (atom_win_key(window, 0, ATOM_KEY_ESC, cancel, NULL) < 0)
		goto done;
	atom_focus(dismiss);
	result = atom_run();
done:
	atom_shutdown();
	return result;
}
