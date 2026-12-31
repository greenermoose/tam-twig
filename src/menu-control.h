/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_MENU_CONTROL_H
#define DOCK_MENU_CONTROL_H

#include <tam_jtree.h>
#include <stdbool.h>
#include <stddef.h>

typedef bool (*dock_menu_cb)(const char *verb, const char *route,
	const char *focused, const char *pointer, char *reply, size_t reply_size);
typedef bool (*dock_shell_cb)(const char *focused, int argc,
	const char *const *argv, char *reply, size_t reply_size);

bool dock_menu_route_valid(const char *name);
int dock_menu_send(const char *route);
int dock_menu_send_verb(const char *verb, const char *route);
int dock_menu_send_prompt(const char *payload);
int dock_osd_send(const char *payload);
int dock_menu_send_close(void);
int dock_shell_send(int argc, char **argv);
bool dock_menu_listen(dock_menu_cb menu_cmd,
	bool (*open_prompt)(tam_jtree *, const char *),
	bool (*show_osd)(tam_jtree *, const char *),
	void (*close_menu)(void), dock_shell_cb shell_cmd);
void dock_menu_stop(void);
/* A NULL output signals session lock or loss of the event stream. */
void dock_desktop_start(void (*click)(const char *output, int x, int y), void (*changed)(void));
void dock_desktop_stop(void);

#include <stdint.h>

struct dock_window_info {
	char id[32];
	char app_id[128];
	char title[256];
	char monitor[64];
	char swallowed_by[32];
	uint32_t tags;
	bool focused;
	bool floating;
	bool fullscreen;
	bool scratchpad;
};

/* The focused output's name, or an empty string. */
void dock_compositor_focused_output(char output[64]);
/* Query the focused tam-pane window and dispatch a key combo via TAM_PANE_SOCKET. */
bool dock_compositor_focused_window(char *id_out, size_t id_size, char *app_out, size_t app_size);
bool dock_compositor_send_key(const char *combo);
size_t dock_compositor_list_windows(struct dock_window_info *out, size_t max_items);
bool dock_compositor_focused_tag(char *monitor_out, size_t mon_size, unsigned int *tag_out);
bool dock_compositor_window_tag(const char *win_id, unsigned int tag, bool move);

#endif
