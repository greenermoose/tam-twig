/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/agents-widget.c"

#include <assert.h>
#include <glib/gstdio.h>

static void test_formatting(void)
{
	g_autofree char *t0 = format_token_count(42);
	g_autofree char *t1 = format_token_count(1500);
	g_autofree char *t2 = format_token_count(24500000);
	g_autofree char *t3 = format_token_count(1200000000LL);
	assert(!strcmp(t0, "42"));
	assert(!strcmp(t1, "1.5K"));
	assert(!strcmp(t2, "24.5M"));
	assert(!strcmp(t3, "1.2B"));

	g_autofree char *m1 = friendly_model_name("claude-opus-4-8-20261101");
	g_autofree char *m2 = friendly_model_name("gpt-5.6-sol");
	g_autofree char *m3 = friendly_model_name("deepseek-r1");
	g_autofree char *m4 = friendly_model_name("");
	assert(!strcmp(m1, "Opus 4.8"));
	assert(!strcmp(m2, "GPT 5.6 Sol"));
	assert(!strcmp(m3, "DeepSeek R1"));
	assert(!strcmp(m4, "Unknown"));

	g_autofree char *w1 = window_title("Session (5-hour)", "");
	g_autofree char *w2 = window_title("7-day weekly", "");
	g_autofree char *w3 = window_title("Monthly (billing cycle)", "");
	g_autofree char *w4 = window_title("Opus 5 (1M context)", "Opus 5");
	assert(!strcmp(w1, "Session"));
	assert(!strcmp(w2, "Weekly"));
	assert(!strcmp(w3, "Monthly"));
	assert(!strcmp(w4, "Opus 5"));

	g_autofree char *c1 = format_money(12.5, "USD");
	g_autofree char *c2 = format_money(7.0, "eur");
	g_autofree char *c3 = format_money(3.25, "CAD");
	assert(!strcmp(c1, "$12.50"));
	assert(!strcmp(c2, "\xe2\x82\xac" "7.00"));
	assert(!strcmp(c3, "CAD 3.25"));

	gint64 future = parse_iso_ms("2030-01-05T12:30:00Z");
	gint64 base = parse_iso_ms("2030-01-03T10:15:00Z");
	g_autofree char *rl = reset_line("2030-01-05T12:30:00Z", future, base);
	assert(g_str_has_prefix(rl, "Resets in 2d 2h 15m at "));
	g_autofree char *expired = reset_line("2030-01-05T12:30:00Z", base, future);
	assert(!*expired);
}

static void test_sync_aggregation(void)
{
	gint64 now = parse_iso_ms("2026-11-30T15:00:00Z");
	const char *s1 =
		"{\"deviceId\":\"desktop\",\"providers\":{"
		"\"claude\":{\"providerName\":\"Claude\",\"scope\":\"device\","
		"\"todayPrompts\":10,\"todaySessions\":2,\"todayTotalTokens\":1000,"
		"\"totalPrompts\":100,\"totalSessions\":20,\"activeDays\":5,"
		"\"activeDates\":[\"2026-11-29\",\"2026-11-30\"],"
		"\"recentDays\":[{\"date\":\"2026-11-30\",\"messageCount\":1000}],"
		"\"modelUsage\":{\"claude-opus-4-8\":{\"inputTokens\":400,\"outputTokens\":600}}},"
		"\"acct\":{\"providerName\":\"Acct\",\"scope\":\"account\","
		"\"todayPrompts\":5,\"totalPrompts\":50,\"activeDays\":3}}}";
	const char *s2 =
		"{\"deviceId\":\"laptop\",\"providers\":{"
		"\"claude\":{\"providerName\":\"Claude\",\"scope\":\"device\","
		"\"todayPrompts\":7,\"todaySessions\":1,\"todayTotalTokens\":500,"
		"\"totalPrompts\":40,\"totalSessions\":8,\"activeDays\":2,"
		"\"activeDates\":[\"2026-11-30\",\"2026-11-28\"],"
		"\"recentDays\":[{\"date\":\"2026-11-30\",\"messageCount\":500}],"
		"\"modelUsage\":{\"claude-opus-4-8\":{\"inputTokens\":100,\"outputTokens\":200}}},"
		"\"acct\":{\"providerName\":\"Acct\",\"scope\":\"account\","
		"\"todayPrompts\":8,\"totalPrompts\":60,\"activeDays\":4}}}";
	GPtrArray *snaps = g_ptr_array_new_with_free_func(put_json);
	g_ptr_array_add(snaps, tam_jtree_parse_strict(s1, strlen(s1), TAM_JTREE_OBJECT));
	g_ptr_array_add(snaps, tam_jtree_parse_strict(s2, strlen(s2), TAM_JTREE_OBJECT));
	tam_jtree *agg = aggregate_snapshots(snaps, now);
	assert(agg != NULL);
	assert(json_i64(agg, "deviceCount") == 2);
	tam_jtree *provs = tam_jtree_object_get(agg, "providers");
	tam_jtree *claude = tam_jtree_object_get(provs, "claude");
	assert(json_i64(claude, "todayPrompts") == 17);
	assert(json_i64(claude, "todayTotalTokens") == 1500);
	assert(json_i64(claude, "activeDays") == 5);
	tam_jtree *acct = tam_jtree_object_get(provs, "acct");
	assert(json_i64(acct, "todayPrompts") == 8);
	assert(json_i64(acct, "totalPrompts") == 60);
	tam_jtree_put(agg);
	g_ptr_array_unref(snaps);
}

static void test_lifecycle_and_panel(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-agents-XXXXXX", NULL);
	assert(tmp != NULL);
	g_autofree char *dir = g_build_filename(tmp, "tamlinux", "agents", "usage", NULL);
	assert(tam_fs_mkdir_p(dir, 0700));
	g_setenv("XDG_STATE_HOME", tmp, true);
	g_setenv("TAMLINUX_AGENTS_OFFLINE", "1", true);

	assert(atom_init() == 0);
	agents_start(NULL);
	agents_update(NULL, true);
	assert(!agents_visible());

	const char *claude_json =
		"{\"id\":\"claude\",\"name\":\"Claude\",\"ready\":true,\"tierLabel\":\"max\","
		"\"todayPrompts\":12,\"todaySessions\":3,\"todayTotalTokens\":500000,"
		"\"totalPrompts\":90,\"totalSessions\":15,\"activeDays\":10,"
		"\"limits\":[{\"label\":\"Session (5-hour)\",\"percent\":0.92,\"resetsAt\":\"2099-01-01T12:00:00Z\"}],"
		"\"recentDays\":[{\"date\":\"2026-11-30\",\"messageCount\":500000}],"
		"\"modelUsage\":{\"claude-opus-4-8\":{\"inputTokens\":1000,\"outputTokens\":2000,\"cacheReadInputTokens\":497000}}}";
	const char *cursor_json =
		"{\"id\":\"cursor\",\"name\":\"Cursor\",\"ready\":true,\"tierLabel\":\"pro\","
		"\"tokensAvailable\":false,\"todayPrompts\":5,\"todaySessions\":1,\"totalPrompts\":20,"
		"\"limits\":[{\"label\":\"Monthly\",\"percent\":0.40,\"resetsAt\":\"2099-01-10T00:00:00Z\"}],"
		"\"balance\":{\"remaining\":4.0,\"funded\":50.0,\"spent\":46.0,\"currency\":\"USD\",\"estimated\":true},"
		"\"recentDays\":[{\"date\":\"2026-11-30\",\"messageCount\":5}]}";
	g_autofree char *p1 = g_build_filename(dir, "claude.json", NULL);
	g_autofree char *p2 = g_build_filename(dir, "cursor.json", NULL);
	assert(g_file_set_contents(p1, claude_json, -1, NULL));
	assert(g_file_set_contents(p2, cursor_json, -1, NULL));

	agents_update(NULL, true);
	assert(agents_visible());
	assert(agents_alarming());
	const char *tip = agents_tooltip();
	assert(strstr(tip, "AI Agent Usage") && strstr(tip, "Claude 92%") &&
		strstr(tip, "Cursor 40%") && g_str_has_suffix(tip, "\n\nfred.agents v" AGENTS_VERSION));

	/* Disabling claude hides it and switches active provider to cursor. */
	const char *cfg_str = "{\"providers\":{\"claude\":{\"enabled\":false}}}";
	tam_jtree *cfg = tam_jtree_parse_strict(cfg_str, strlen(cfg_str), TAM_JTREE_OBJECT);
	agents_update(cfg, true);
	assert(agents_visible());
	assert(agents_alarming()); /* cursor balance 4/50 <= 10% */
	assert(!strstr(agents_tooltip(), "Claude"));
	assert(strstr(agents_tooltip(), "Cursor 40%"));
	tam_jtree_put(cfg);

	/* Re-enable both and verify offscreen panel rendering, pinned tabs, and hover switching. */
	agents_update(NULL, true);
	atom_widget *win = atom_win_offscreen(400, 500, 120);
	assert(win != NULL);
	assert(agents_panel(win, NULL));
	assert(open_panel != NULL);
	assert(open_panel->tab_bar != NULL);
	assert(open_panel->tab_buttons != NULL && open_panel->tab_buttons->len == 2);
	assert(atom_win_render(win) != NULL);

	/* Tab strip is positioned at the top above the details pane, and footer below it. */
	struct atom_rect tab_geom = atom_geometry(open_panel->tab_bar);
	struct atom_rect det_geom = atom_geometry(open_panel->details_host);
	struct atom_rect ftr_geom = atom_geometry(open_panel->footer_slot);
	assert(tab_geom.h > 0 && det_geom.y >= tab_geom.y + tab_geom.h);
	assert(ftr_geom.h > 0 && ftr_geom.y >= det_geom.y + det_geom.h);

	/* Version message is right-aligned in the pinned footer. */
	assert(open_panel->footer_version != NULL);
	assert(!strcmp(atom_label_text_get(open_panel->footer_version),
		"fred.agents v" AGENTS_VERSION));
	struct atom_rect ver_geom = atom_geometry(open_panel->footer_version);
	assert(ver_geom.w > 0 && ver_geom.x > ftr_geom.x + ftr_geom.w / 2);

	/* Panel anticipates the tallest provider so switching tabs does not grow height. */
	assert(open_panel->anticipated_h > 0);
	int height_claude = atom_widget_content_height(open_panel->root, 400);

	/* Hovering a tab switches immediately without destroying tab widgets. */
	atom_widget *tab0 = g_ptr_array_index(open_panel->tab_buttons, 0);
	atom_widget *tab1 = g_ptr_array_index(open_panel->tab_buttons, 1);
	assert(!strcmp(selected_provider(NULL)->id, "claude"));
	panel_widget_hover(win, tab1, open_panel);
	assert(!strcmp(selected_provider(NULL)->id, "cursor"));
	assert(g_ptr_array_index(open_panel->tab_buttons, 0) == tab0);
	assert(g_ptr_array_index(open_panel->tab_buttons, 1) == tab1);
	assert(atom_win_render(win) != NULL);
	int height_cursor = atom_widget_content_height(open_panel->root, 400);
	assert(height_cursor == height_claude);

	/* Leaving the tab strip keeps the hovered provider active. */
	panel_widget_hover(win, NULL, open_panel);
	assert(!strcmp(selected_provider(NULL)->id, "cursor"));

	/* Clicking a tab and cycling with agents_next still switch cleanly. */
	atom_emit(tab0, ATOM_CLICKED);
	assert(!strcmp(selected_provider(NULL)->id, "claude"));
	agents_next();
	assert(!strcmp(selected_provider(NULL)->id, "cursor"));
	assert(atom_win_render(win) != NULL);

	/* Disabling a provider while open updates the tab bar to the remaining provider. */
	tam_jtree *cfg2 = tam_jtree_parse_strict(cfg_str, strlen(cfg_str), TAM_JTREE_OBJECT);
	agents_update(cfg2, true);
	tam_jtree_put(cfg2);
	assert(open_panel->tab_buttons->len == 1);
	assert(!strcmp(selected_provider(NULL)->id, "cursor"));
	assert(atom_win_render(win) != NULL);

	atom_del(win);
	assert(open_panel == NULL);

	agents_stop();
	agents_stop(); /* double-stop must be safe */
	atom_shutdown();

	g_unlink(p1);
	g_unlink(p2);
	g_rmdir(dir);
	g_autofree char *d1 = g_build_filename(tmp, "tamlinux", "agents", NULL);
	g_autofree char *d2 = g_build_filename(tmp, "tamlinux", NULL);
	g_rmdir(d1);
	g_rmdir(d2);
	g_rmdir(tmp);
}

static void test_sync_settings_and_merge_end_to_end(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-agents-sync-XXXXXX", NULL);
	assert(tmp != NULL);
	g_autofree char *dir = g_build_filename(tmp, "tamlinux", "agents", "usage", NULL);
	g_autofree char *sync_dir = g_build_filename(tmp, "sync", NULL);
	assert(tam_fs_mkdir_p(dir, 0700));
	g_setenv("XDG_STATE_HOME", tmp, true);
	g_setenv("TAMLINUX_AGENTS_OFFLINE", "1", true);

	assert(atom_init() == 0);
	agents_start(NULL);

	const char *claude_json =
		"{\"id\":\"claude\",\"name\":\"Claude\",\"ready\":true,\"tierLabel\":\"max\","
		"\"todayPrompts\":10,\"todaySessions\":2,\"todayTotalTokens\":1000,"
		"\"totalPrompts\":100,\"totalSessions\":20,\"activeDays\":2,"
		"\"activeDates\":[\"2026-11-29\",\"2026-11-30\"],"
		"\"limits\":[{\"label\":\"Session (5-hour)\",\"percent\":0.42,\"resetsAt\":\"2099-01-01T12:00:00Z\"}],"
		"\"balance\":{\"remaining\":25.0,\"funded\":50.0,\"spent\":25.0,\"currency\":\"USD\"}}";
	const char *cursor_json =
		"{\"id\":\"cursor\",\"name\":\"Cursor\",\"ready\":true,\"scope\":\"device\","
		"\"tokensAvailable\":false,\"todayPrompts\":5,\"todaySessions\":1,"
		"\"totalPrompts\":20,\"totalSessions\":4,\"activeDays\":2}";
	g_autofree char *p1 = g_build_filename(dir, "claude.json", NULL);
	g_autofree char *p2 = g_build_filename(dir, "cursor.json", NULL);
	assert(g_file_set_contents(p1, claude_json, -1, NULL));
	assert(g_file_set_contents(p2, cursor_json, -1, NULL));

	/* Configure all four sync settings plus refreshIntervalSec clamping. */
	g_autofree char *cfg_str = g_strdup_printf(
		"{\"refreshIntervalSec\":10,\"syncMode\":\"On\",\"syncDir\":\"%s\","
		"\"syncFileName\":\"workstation-1\",\"syncDeviceId\":\"bosgame\"}",
		sync_dir);
	tam_jtree *cfg = tam_jtree_parse_strict(cfg_str, strlen(cfg_str), TAM_JTREE_OBJECT);
	assert(cfg != NULL);
	agents_update(cfg, true);
	assert(refresh_interval_sec == MIN_REFRESH_SEC);
	assert(sync_status == NULL);

	/* Verify atomic 0600 local snapshot omits limits and balance. */
	g_autofree char *local_snap = g_build_filename(sync_dir, "workstation-1.json", NULL);
	struct stat st;
	assert(stat(local_snap, &st) == 0);
	assert((st.st_mode & 0777) == 0600);
	tam_jtree *snap_doc = tam_jtree_read_file(local_snap, JSON_LIMIT, TAM_JTREE_OBJECT, NULL);
	assert(snap_doc != NULL);
	assert(!strcmp(tam_jtree_str(snap_doc, "deviceId", ""), "bosgame"));
	tam_jtree *snap_claude = tam_jtree_object_get(tam_jtree_object_get(snap_doc, "providers"), "claude");
	assert(snap_claude != NULL);
	assert(tam_jtree_object_get(snap_claude, "limits") == NULL);
	assert(tam_jtree_object_get(snap_claude, "balance") == NULL);
	tam_jtree_put(snap_doc);

	/* Drop a hidden dotfile (must be ignored) and a peer snapshot with
	 * disjoint activeDates, prompt-only summing, and a remote-only provider. */
	g_autofree char *dot_snap = g_build_filename(sync_dir, ".syncthing.ghost.json", NULL);
	const char *ghost_json =
		"{\"deviceId\":\"ghost\",\"providers\":{\"ghost\":{\"providerName\":\"Ghost\","
		"\"todayPrompts\":99,\"totalPrompts\":99}}}";
	assert(g_file_set_contents(dot_snap, ghost_json, -1, NULL));

	g_autofree char *peer_snap = g_build_filename(sync_dir, "toughbook.json", NULL);
	const char *peer_json =
		"{\"deviceId\":\"toughbook\",\"providers\":{"
		"\"claude\":{\"providerName\":\"Claude\",\"scope\":\"device\","
		"\"todayPrompts\":7,\"todaySessions\":1,\"todayTotalTokens\":500,"
		"\"totalPrompts\":40,\"totalSessions\":8,\"activeDays\":2,"
		"\"activeDates\":[\"2026-11-27\",\"2026-11-28\"]},"
		"\"cursor\":{\"providerName\":\"Cursor\",\"scope\":\"device\","
		"\"tokensAvailable\":false,\"todayPrompts\":9,\"todaySessions\":2,"
		"\"totalPrompts\":30,\"totalSessions\":6,\"activeDays\":3},"
		"\"antigravity\":{\"providerName\":\"Antigravity\",\"scope\":\"device\","
		"\"tokensAvailable\":false,\"todayPrompts\":3,\"todaySessions\":1,"
		"\"totalPrompts\":12,\"totalSessions\":4,\"activeDays\":1}}}";
	assert(g_file_set_contents(peer_snap, peer_json, -1, NULL));

	/* Offline agents_refresh picks up the new peer snapshot without local edits. */
	agents_refresh();
	assert(providers->len == 3);
	const struct provider *p_claude = NULL, *p_cursor = NULL, *p_agy = NULL;
	for (guint i = 0; i < providers->len; i++) {
		const struct provider *p = g_ptr_array_index(providers, i);
		assert(strcmp(p->id, "ghost") != 0);
		if (!strcmp(p->id, "claude")) p_claude = p;
		if (!strcmp(p->id, "cursor")) p_cursor = p;
		if (!strcmp(p->id, "antigravity")) p_agy = p;
	}
	assert(p_claude && p_claude->sync_enabled && p_claude->sync_device_count == 2);
	assert(p_claude->today_prompts == 17 && p_claude->total_prompts == 140);
	assert(p_claude->active_days == 4); /* union of 4 distinct dates */
	assert(p_claude->limits && p_claude->limits->len == 1); /* local limits preserved */
	assert(p_cursor && !p_cursor->tokens_available);
	assert(p_cursor->today_prompts == 14 && p_cursor->total_prompts == 50);
	assert(p_agy && p_agy->sync_enabled && p_agy->total_prompts == 12);

	/* Disabling a remote-only provider hides it. */
	g_autofree char *cfg_dis_str = g_strdup_printf(
		"{\"syncMode\":\"On\",\"syncDir\":\"%s\",\"syncFileName\":\"workstation-1\","
		"\"syncDeviceId\":\"bosgame\",\"providers\":{\"antigravity\":{\"enabled\":false}}}",
		sync_dir);
	tam_jtree *cfg_dis = tam_jtree_parse_strict(cfg_dis_str, strlen(cfg_dis_str), TAM_JTREE_OBJECT);
	agents_update(cfg_dis, true);
	tam_jtree_put(cfg_dis);
	assert(providers->len == 2);

	/* Turning syncMode off restores local-only totals. */
	tam_jtree *cfg_off = tam_jtree_parse_strict("{\"syncMode\":\"Off\"}", 18, TAM_JTREE_OBJECT);
	agents_update(cfg_off, true);
	tam_jtree_put(cfg_off);
	tam_jtree_put(cfg);
	assert(providers->len == 2);
	const struct provider *local_claude = g_ptr_array_index(providers, 0);
	assert(!strcmp(local_claude->id, "claude") && !local_claude->sync_enabled);
	assert(local_claude->total_prompts == 100);

	agents_stop();
	atom_shutdown();

	g_unlink(local_snap);
	g_unlink(dot_snap);
	g_unlink(peer_snap);
	g_rmdir(sync_dir);
	g_unlink(p1);
	g_unlink(p2);
	g_rmdir(dir);
	g_autofree char *d1 = g_build_filename(tmp, "tamlinux", "agents", NULL);
	g_autofree char *d2 = g_build_filename(tmp, "tamlinux", NULL);
	g_rmdir(d1);
	g_rmdir(d2);
	g_rmdir(tmp);
}

static void test_absent_failed_and_stale_providers(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-agents-edge-XXXXXX", NULL);
	assert(tmp != NULL);
	g_autofree char *dir = g_build_filename(tmp, "tamlinux", "agents", "usage", NULL);
	assert(tam_fs_mkdir_p(dir, 0700));
	g_setenv("XDG_STATE_HOME", tmp, true);
	g_setenv("TAMLINUX_AGENTS_OFFLINE", "1", true);

	assert(atom_init() == 0);
	agents_start(NULL);

	/* Absent/empty provider (zero stats and no limits/balance) stays hidden. */
	g_autofree char *p_empty = g_build_filename(dir, "empty.json", NULL);
	assert(g_file_set_contents(p_empty,
		"{\"id\":\"empty\",\"name\":\"Empty\",\"ready\":false,\"totalPrompts\":0,\"limits\":[]}",
		-1, NULL));
	agents_update(NULL, true);
	assert(!agents_visible());

	atom_widget *win = atom_win_offscreen(400, 500, 120);
	assert(win != NULL);
	assert(agents_panel(win, NULL));
	assert(atom_win_render(win) != NULL);

	/* Failed/unauthenticated provider with local stats + stale limits provider. */
	g_autofree char *p_fail = g_build_filename(dir, "claude.json", NULL);
	assert(g_file_set_contents(p_fail,
		"{\"id\":\"claude\",\"name\":\"Claude\",\"ready\":true,\"tierLabel\":\"max\","
		"\"usageStatusText\":\"Sign in required\",\"authHelpText\":\"Run claude login.\","
		"\"totalPrompts\":15,\"todayPrompts\":2,\"limits\":[]}",
		-1, NULL));
	g_autofree char *p_stale = g_build_filename(dir, "codex.json", NULL);
	assert(g_file_set_contents(p_stale,
		"{\"id\":\"codex\",\"name\":\"Codex\",\"ready\":true,\"tierLabel\":\"pro\","
		"\"limitsStale\":true,\"limitsUpdatedAt\":\"2026-12-06T12:00:00Z\","
		"\"totalPrompts\":30,\"limits\":["
		"{\"label\":\"Session (5-hour)\",\"percent\":0.80,\"resetsAt\":\"2020-01-01T00:00:00Z\"},"
		"{\"label\":\"Weekly (7-day)\",\"percent\":0.55,\"resetsAt\":\"2099-01-01T00:00:00Z\"}]}",
		-1, NULL));

	agents_update(NULL, true);
	assert(agents_visible());
	assert(providers->len == 2);
	const char *tip = agents_tooltip();
	assert(strstr(tip, "Claude \xc2\xb7 unknown") != NULL);
	assert(strstr(tip, "Codex 55%") != NULL);
	assert(strstr(tip, "last known") != NULL);

	/* Expired window was dropped from codex while unexpired window remains. */
	const struct provider *p_claude = g_ptr_array_index(providers, 0);
	const struct provider *p_codex = g_ptr_array_index(providers, 1);
	assert(!strcmp(p_claude->id, "claude") && !strcmp(p_claude->usage_status, "Sign in required"));
	assert(!strcmp(p_claude->auth_help, "Run claude login."));
	assert(!strcmp(p_codex->id, "codex") && p_codex->limits_stale && p_codex->limits->len == 1);
	assert(atom_win_render(win) != NULL);

	/* Switch to codex (stale limits) and render cleanly. */
	agents_next();
	assert(!strcmp(selected_provider(NULL)->id, "codex"));
	assert(atom_win_render(win) != NULL);

	atom_del(win);
	agents_stop();
	atom_shutdown();

	g_unlink(p_empty);
	g_unlink(p_fail);
	g_unlink(p_stale);
	g_rmdir(dir);
	g_autofree char *d1 = g_build_filename(tmp, "tamlinux", "agents", NULL);
	g_autofree char *d2 = g_build_filename(tmp, "tamlinux", NULL);
	g_rmdir(d1);
	g_rmdir(d2);
	g_rmdir(tmp);
}

int main(void)
{
	test_formatting();
	test_sync_aggregation();
	test_lifecycle_and_panel();
	test_sync_settings_and_merge_end_to_end();
	test_absent_failed_and_stale_providers();
	return 0;
}
