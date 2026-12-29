/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/bar-widgets.c"

#include <assert.h>
#include <stdio.h>

static void test_parse_desktop_modes_and_rejection(void)
{
	/* Single output '-' mode: 9 tags */
	struct desktop_state *single = parse_desktop(
		"desktop\t-\t9\t1\t5\t0\n"
		"output\tDP-1\t1\n"
		"window\t1\t\tTerminal\n"
		"window\t4\t\tBrowser\n");
	assert(single != NULL);
	assert(single->mode == '-');
	assert(single->count == 9);
	assert(single->occupied == 5);
	assert(single->outputs->len == 1);
	assert(single->windows->len == 2);
	free_desktop(single);

	/* Three-output Tuple mode 'T': 3 sets (width=3, count=9/3=3) with focus flags */
	struct desktop_state *set3 = parse_desktop(
		"desktop\tT\t3\t3\t7\t2\n"
		"output\tDP-1\t1\t0\n"
		"output\tDP-2\t1\t1\n"
		"output\tHDMI-A-1\t1\t2\n"
		"window\t1\t\tLeftApp\n"
		"window\t2\t\tCenterApp\n"
		"window\t4\t\tRightApp\n"
		"window\t0\tDP-2\tPinnedLocal\n");
	assert(set3 != NULL);
	assert(set3->mode == 'T');
	assert(set3->count == 3);
	assert(set3->omitted == 2);
	assert(set3->outputs->len == 3);
	assert(set3->windows->len == 4);

	/* Verify preview_titles formatting and focus flags/annotations */
	desktop = set3;
	const char *names[] = { "DP-1", "DP-2", "HDMI-A-1" };
	for (unsigned i = 0; i < 3; i++) {
		const struct desktop_output *output = desktop_output(names[i]);
		assert(button_tag(output, 1) == 1 + i);
		assert(button_tag(output, 2) == 4 + i);
		assert(button_tag(output, 3) == 7 + i);
	}
	assert(!desktop_output("DP-1")->focused && !desktop_output("DP-1")->pointer);
	assert(desktop_output("DP-2")->focused && !desktop_output("DP-2")->pointer);
	assert(!desktop_output("HDMI-A-1")->focused && desktop_output("HDMI-A-1")->pointer);
	GString *preview = desktop_tooltip(desktop_output("DP-2"), 1);
	assert(g_str_has_prefix(preview->str, "Tag 2\n"));
	assert(strstr(preview->str, "DP-1 · Tag 1\nLeftApp"));
	assert(strstr(preview->str, "DP-2 · Tag 2 (focused)\nCenterApp\nPinnedLocal"));
	assert(strstr(preview->str, "HDMI-A-1 · Tag 3 (pointer)\nRightApp"));
	g_string_free(preview, TRUE);
	set3->occupied = 1u << 4;
	for (unsigned i = 0; i < 3; i++)
		assert(tag_occupied(button_tag(desktop_output(names[i]), 2)) == (i == 1));
	GString *tip = g_string_new("Set 1");
	preview_titles(tip, 1u << 0, "DP-1");
	assert(strstr(tip->str, "LeftApp") != NULL);
	assert(strstr(tip->str, "More windows") == NULL);
	g_string_free(tip, TRUE);

	tip = g_string_new("Set 1 center");
	preview_titles(tip, 1u << 1, "DP-2");
	assert(strstr(tip->str, "CenterApp") != NULL);
	assert(strstr(tip->str, "PinnedLocal") != NULL);
	assert(strstr(tip->str, "More windows") != NULL); /* omitted bit 2 */
	g_string_free(tip, TRUE);

	tip = g_string_new("Empty tag");
	preview_titles(tip, 1u << 8, "DP-1");
	assert(strstr(tip->str, "No windows") != NULL);
	g_string_free(tip, TRUE);

	assert(output_has_local_windows("DP-2"));
	assert(!output_has_local_windows("DP-1"));
	desktop = NULL;
	free_desktop(set3);

	/* An output row without focus flags makes no focus claim */
	desktop = parse_desktop("desktop\tT\t4\t2\t0\t0\n"
		"output\tDP-2\t4\noutput\tDP-1\t4\n");
	assert(desktop);
	assert(!desktop_output("DP-2")->focused && !desktop_output("DP-2")->pointer);
	assert(!desktop_output("DP-1")->focused && !desktop_output("DP-1")->pointer);
	GString *unflagged = desktop_tooltip(desktop_output("DP-1"), 1);
	assert(!strstr(unflagged->str, "(focused)") && !strstr(unflagged->str, "(pointer)"));
	g_string_free(unflagged, TRUE);
	for (unsigned n = 1; n <= 4; n++) {
		assert(button_tag(desktop_output("DP-2"), n) == 2 * n - 1);
		assert(button_tag(desktop_output("DP-1"), n) == 2 * n);
	}
	free_desktop(desktop);
	desktop = NULL;

	/* Mirror 'M' and Wend 'W' on 2 outputs */
	struct desktop_state *mir = parse_desktop(
		"desktop\tM\t9\t2\t3\t0\n"
		"output\tDP-1\t2\n"
		"output\tDP-2\t2\n");
	assert(mir != NULL && mir->mode == 'M' && mir->count == 9);
	free_desktop(mir);

	struct desktop_state *wend = parse_desktop(
		"desktop\tW\t9\t2\t3\t0\n"
		"output\tDP-1\t1\n"
		"output\tDP-2\t4\n");
	assert(wend != NULL && wend->mode == 'W' && wend->count == 9);
	free_desktop(wend);

	/* Reject invalid snapshots */
	assert(parse_desktop("desktop\tX\t9\t2\t0\t0\noutput\tDP-1\t1\noutput\tDP-2\t1\n") == NULL);
	assert(parse_desktop("desktop\t-\t9\t2\t0\t0\noutput\tDP-1\t1\noutput\tDP-2\t1\n") == NULL);
	assert(parse_desktop("desktop\tT\t9\t3\t0\t0\noutput\tDP-1\t1\noutput\tDP-2\t1\noutput\tDP-3\t1\n") == NULL);
	assert(parse_desktop("desktop\tW\t9\t2\t512\t0\noutput\tDP-1\t1\noutput\tDP-2\t1\n") == NULL);
	/* Duplicate output and out-of-range focus flags rejected */
	assert(parse_desktop("desktop\tW\t9\t2\t0\t0\noutput\tDP-1\t1\noutput\tDP-1\t1\n") == NULL);
	assert(parse_desktop("desktop\tW\t9\t2\t0\t0\noutput\tDP-1\t1\t4\noutput\tDP-2\t1\t0\n") == NULL);
	assert(parse_desktop("desktop\tW\t9\t2\t0\t0\noutput\tDP-1\t1\tx\noutput\tDP-2\t1\t0\n") == NULL);
}

static void test_parse_tags_legacy(void)
{
	GHashTable *snap = parse_tags(
		"tag\tmonitor=DP-1\tview=1\toccupied=5\tprev_view=2\tfocused=1\n"
		"tag\tmonitor=DP-2\tview=2\toccupied=2\tfocused=0\n");
	assert(snap != NULL);
	struct tag_state *s1 = g_hash_table_lookup(snap, "DP-1");
	struct tag_state *s2 = g_hash_table_lookup(snap, "DP-2");
	assert(s1 && s1->view == 1 && s1->occupied == 5 && s1->focused);
	assert(s2 && s2->view == 2 && s2->occupied == 2 && !s2->focused);
	g_hash_table_unref(snap);

	/* A row without focused= makes no focus claim */
	snap = parse_tags("tag\tmonitor=DP-1\tview=1\toccupied=0\n");
	assert(snap && !((struct tag_state *)g_hash_table_lookup(snap, "DP-1"))->focused);
	g_hash_table_unref(snap);

	assert(parse_tags("tag\tmonitor=DP-1\tview=0\toccupied=0\n") == NULL);
	assert(parse_tags("tag\tmonitor=DP-1\tview=1\toccupied=0\tfocused=2\n") == NULL);
	assert(parse_tags("bogus\tmonitor=DP-1\tview=1\toccupied=0\n") == NULL);
}

static void test_indicator_settings_stock_and_user(void)
{
	/* Stock defaults: all 5 indicators in canonical order, always_show = false */
	bar_widgets_settings(NULL);
	assert(!always_show);
	assert(order_count == INDICATOR_COUNT);
	assert(order[0] == RECORDING);
	assert(order[1] == REMINDER);
	assert(order[2] == NIGHTLIGHT);
	assert(order[3] == DND);
	assert(order[4] == STAY_AWAKE);

	/* User layout with string items, duplicate, and unknown ID */
	const char *items_json = "{\"alwaysShow\":true,\"items\":[\"Dnd\",\"NightLight\",\"Dnd\",\"Unknown\",\"StayAwake\"]}";
	tam_jtree *cfg = tam_jtree_parse_n(items_json, strlen(items_json), 0);
	assert(cfg != NULL);
	bar_widgets_settings(cfg);
	tam_jtree_put(cfg);
	assert(always_show);
	assert(order_count == 3);
	assert(order[0] == DND);
	assert(order[1] == NIGHTLIGHT);
	assert(order[2] == STAY_AWAKE);

	/* User layout with object-form `indicators` alias */
	const char *obj_json = "{\"alwaysShow\":false,\"indicators\":[{\"id\":\"ScreenRecording\"},{\"id\":\"Reminder\"}]}";
	cfg = tam_jtree_parse_n(obj_json, strlen(obj_json), 0);
	assert(cfg != NULL);
	bar_widgets_settings(cfg);
	tam_jtree_put(cfg);
	assert(!always_show);
	assert(order_count == 2);
	assert(order[0] == RECORDING);
	assert(order[1] == REMINDER);

	/* Restore stock defaults */
	bar_widgets_settings(NULL);
}

static void test_indicator_states_and_tooltips(void)
{
	/* ScreenRecording: exit 0 -> ACTIVE, exit 1 -> INACTIVE, exit 2 -> UNAVAILABLE */
	tam_exec_result_t r = { .exit_code = 0 };
	indicators[RECORDING].state = indicator_state(&indicators[RECORDING], &r);
	assert(indicators[RECORDING].state == ACTIVE);
	assert(!strcmp(indicator_tip(&indicators[RECORDING]), "Stop recording"));

	r.exit_code = 1;
	indicators[RECORDING].state = indicator_state(&indicators[RECORDING], &r);
	assert(indicators[RECORDING].state == INACTIVE);
	assert(!strcmp(indicator_tip(&indicators[RECORDING]), "Screen recording"));

	r.exit_code = 2;
	assert(indicator_state(&indicators[RECORDING], &r) == UNAVAILABLE);

	/* Reminder: JSON count + custom tooltip */
	char rem_active[] = "{\"count\":2,\"tooltip\":\"Standup at 10:00\"}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = rem_active, .stdout_len = strlen(rem_active) };
	indicators[REMINDER].state = indicator_state(&indicators[REMINDER], &r);
	assert(indicators[REMINDER].state == ACTIVE);
	assert(!strcmp(indicator_tip(&indicators[REMINDER]), "Standup at 10:00"));

	char rem_empty[] = "{\"count\":0,\"tooltip\":\"\"}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = rem_empty, .stdout_len = strlen(rem_empty) };
	indicators[REMINDER].state = indicator_state(&indicators[REMINDER], &r);
	assert(indicators[REMINDER].state == INACTIVE);
	assert(!strcmp(indicator_tip(&indicators[REMINDER]), "Reminder"));

	/* NightLight: JSON enabled */
	char nl_on[] = "{\"enabled\":true}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = nl_on, .stdout_len = strlen(nl_on) };
	indicators[NIGHTLIGHT].state = indicator_state(&indicators[NIGHTLIGHT], &r);
	assert(indicators[NIGHTLIGHT].state == ACTIVE);
	assert(!strcmp(indicator_tip(&indicators[NIGHTLIGHT]), "Day Light"));

	char nl_off[] = "{\"enabled\":false}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = nl_off, .stdout_len = strlen(nl_off) };
	indicators[NIGHTLIGHT].state = indicator_state(&indicators[NIGHTLIGHT], &r);
	assert(indicators[NIGHTLIGHT].state == INACTIVE);
	assert(!strcmp(indicator_tip(&indicators[NIGHTLIGHT]), "Night Light"));

	/* Dnd: plain text "on" / "off" / invalid */
	char dnd_on[] = "on\n";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = dnd_on, .stdout_len = strlen(dnd_on) };
	indicators[DND].state = indicator_state(&indicators[DND], &r);
	assert(indicators[DND].state == ACTIVE);
	assert(!strcmp(indicator_tip(&indicators[DND]), "Allow Notifications"));

	char dnd_off[] = "off\n";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = dnd_off, .stdout_len = strlen(dnd_off) };
	indicators[DND].state = indicator_state(&indicators[DND], &r);
	assert(indicators[DND].state == INACTIVE);
	assert(!strcmp(indicator_tip(&indicators[DND]), "Silence Notifications"));

	char dnd_bad[] = "maybe\n";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = dnd_bad, .stdout_len = strlen(dnd_bad) };
	assert(indicator_state(&indicators[DND], &r) == UNAVAILABLE);

	/* StayAwake: JSON enabled */
	char sa_on[] = "{\"enabled\":true}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = sa_on, .stdout_len = strlen(sa_on) };
	indicators[STAY_AWAKE].state = indicator_state(&indicators[STAY_AWAKE], &r);
	assert(indicators[STAY_AWAKE].state == ACTIVE);
	assert(!strcmp(indicator_tip(&indicators[STAY_AWAKE]), "Allow Idle Lock"));

	char sa_off[] = "{\"enabled\":false}";
	r = (tam_exec_result_t){ .exit_code = 0, .stdout_buf = sa_off, .stdout_len = strlen(sa_off) };
	indicators[STAY_AWAKE].state = indicator_state(&indicators[STAY_AWAKE], &r);
	assert(indicators[STAY_AWAKE].state == INACTIVE);
	assert(!strcmp(indicator_tip(&indicators[STAY_AWAKE]), "Stay Awake"));

	/* Supported IDs */
	assert(bar_widgets_supported("fred.workspaces"));
	assert(bar_widgets_supported("tamlinux.indicators"));
	assert(!bar_widgets_supported("fred.clock"));
}

static void test_pane_bin_follows_session(void)
{
	g_unsetenv("TAM_PANE_BIN");
	assert(strcmp(pane_bin(), "tam-pane") == 0);
	assert(g_setenv("TAM_PANE_BIN", "/bin/sh", TRUE));
	assert(strcmp(pane_bin(), "/bin/sh") == 0);
	assert(g_setenv("TAM_PANE_BIN", "relative/tam-pane", TRUE));
	assert(strcmp(pane_bin(), "tam-pane") == 0);
	assert(g_setenv("TAM_PANE_BIN", "/nonexistent/tam-pane", TRUE));
	assert(strcmp(pane_bin(), "tam-pane") == 0);
	g_unsetenv("TAM_PANE_BIN");
}

int main(void)
{
	test_pane_bin_follows_session();
	test_parse_desktop_modes_and_rejection();
	test_parse_tags_legacy();
	test_indicator_settings_stock_and_user();
	test_indicator_states_and_tooltips();
	puts("bar-widgets: desktop parsing, previews, indicator settings and states passed");
	return 0;
}
