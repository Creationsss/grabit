// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/ui.h"

#include "ui/settings_events.h"
#include "ui/settings_hist.h"
#include "ui/settings_internal.h"
#include "ui/settings_view.h"
#include "ui/window.h"
#include "util/log.h"
#include "util/paths.h"
#include "wl/wl.h"

#include <curl/curl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <unistd.h>

static void on_focus_gained(struct ui_window *w) {
	struct settings_state *st = w->user;
	if (set_reload_stale(st)) ui_window_damage(w);
	set_history_check(st);
}

#define WATCH_MASK (IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM)

static void watch_files(int fd) {
	if (paths_mkdir_p(paths_state_dir(), 0755) == 0) inotify_add_watch(fd, paths_state_dir(), WATCH_MASK);
	config_watch_add(fd);
}

static void on_watch(struct ui_window *w) {
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	while (read(w->watch_fd, buf, sizeof buf) > 0)
		;
	watch_files(w->watch_fd);
	on_focus_gained(w);
}

#define PAGE_KEY "gui.settings_page"

static void open_at(struct settings_state *st, const char *what) {
	if (!what || !*what) {
		const char *last = config_get(&st->cfg, PAGE_KEY);
		for (size_t i = 0; last && i < st->n_pages; i++)
			if (strcmp(st->pages[i].title, last) == 0) st->page = i;
		return;
	}
	size_t n = strlen(what), hits = 0, hit = 0, top_hits = 0, top_hit = 0;
	for (size_t i = 0; i < st->n_pages; i++) {
		if (strcasecmp(st->pages[i].title, what) == 0) {
			st->page = i;
			return;
		}
		if (strncasecmp(st->pages[i].title, what, n) == 0) {
			hits++;
			hit = i;
			if (!st->pages[i].bottom) {
				top_hits++;
				top_hit = i;
			}
		}
	}
	if (hits == 1 || top_hits == 1) {
		st->page = hits == 1 ? hit : top_hit;
		return;
	}
	ui_text_set(&st->search, what);
	settings_filter(st);
	st->area = AREA_SEARCH;
}

#define SIZE_KEY "gui.settings_size"

static void saved_size(struct config *cfg, int32_t *w, int32_t *h) {
	const char *v = config_get(cfg, SIZE_KEY);
	int sw = 0, sh = 0;
	char end = 0;
	if (!v || sscanf(v, "%dx%d%c", &sw, &sh, &end) != 2 || sw < 1 || sh < 1) return;
	*w = sw;
	*h = sh;
}

static void put_state(struct config *cfg, const char *key, const char *v) {
	const char *cur = config_get(cfg, key);
	if (cur && strcmp(cur, v) == 0) return;
	const char *keys[] = {key}, *vals[] = {v};
	(void)config_state_put(cfg, keys, vals, 1);
}

static void save_size(struct config *cfg, const struct ui_window *win) {
	if (ui_window_snapped(win) || win->width < 1 || win->height < 1) return;
	char v[32];
	snprintf(v, sizeof v, "%dx%d", win->width, win->height);
	put_state(cfg, SIZE_KEY, v);
}

static int grabit_settings_main(const char *what) {
	signal(SIGCHLD, SIG_DFL);
	curl_global_init(CURL_GLOBAL_DEFAULT);
	struct grabit_wl_state wls;
	if (grabit_wl_init(&wls) != 0) return 1;
	struct settings_state st;
	if (settings_state_open(&st, &wls) != 0) {
		grabit_wl_finish(&wls);
		return 1;
	}

	open_at(&st, what);
	set_icons_start(&st);

	struct ui_window win = {
		.user = &st,
		.on_draw = set_draw,
		.on_button = set_on_button,
		.on_motion = set_on_motion,
		.on_leave = set_on_leave,
		.on_scroll = set_on_scroll,
		.on_key = set_on_key,
		.on_focus_lost = set_on_focus_lost,
		.on_focus_gained = on_focus_gained,
		.on_timer = set_on_timer,
		.watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC),
		.on_drag = set_on_drag,
		.on_drop = set_on_drop,
	};
	st.win = &win;
	if (win.watch_fd >= 0) {
		watch_files(win.watch_fd);
		win.on_watch = on_watch;
	}
	set_arm_timer(&st);

	int rc = 1;
	int32_t w = 980, h = 680;
	saved_size(&st.cfg, &w, &h);
	if (ui_window_open(&win, &wls, "grabit settings", w, h) == 0) {
		rc = ui_window_run(&win) == 0 ? 0 : 1;
		set_commit_edit(&st);
		save_size(&st.cfg, &win);
		if (st.page < st.n_pages) put_state(&st.cfg, PAGE_KEY, st.pages[st.page].title);
	}
	ui_window_finish(&win);
	if (win.watch_fd >= 0) close(win.watch_fd);
	wl_display_roundtrip(wls.display);

	settings_state_close(&st);
	grabit_wl_finish(&wls);
	return rc;
}

int cmd_settings(int argc, char **argv) {
	if (argc > 0 && (strcmp(argv[0], "--help") == 0 || strcmp(argv[0], "-h") == 0)) {
		puts("Usage: grabit settings [<page>|<search>]");
		puts("");
		puts("Opens the settings ui.");
		puts("");
		puts("<page> opens that page (general, capture, region, editor, recording,");
		puts("uploads, plugins, ocr, cards, appearance, keybinds, upload, history);");
		puts("anything else is searched. With no page it opens the last one used.");
		puts("Quote a name with spaces, e.g. grabit settings \"OCR history\".");
		return 0;
	}
	if (argc > 1) {
		log_error("usage: grabit settings [<page>|<search>]");
		return 2;
	}
	return grabit_settings_main(argc ? argv[0] : NULL);
}
