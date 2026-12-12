// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/internal.h"

#include "ui/settings/hist.h"
#include "ui/settings/jobs.h"
#include "ui/settings/uploaders.h"
#include "ui/settings/view.h"
#include "ui/theme.h"
#include "ui/window.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"
#include "wl/wl.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void update_banner(struct settings_state *st) {
	st->banner[0] = '\0';
	if (st->cfg.unparsed)
		snprintf(st->banner, sizeof st->banner,
				 "%s does not parse; fix it before changing settings here",
				 paths_config_file());
}

static bool stamps_changed(const struct settings_state *st) {
	return config_stamp() != st->cfg_stamp ||
		   grabit_file_mtime_ns(paths_state_file()) != st->state_stamp;
}

int set_reload(struct settings_state *st) {
	struct config fresh;
	int64_t cfg = config_stamp(), state = grabit_file_mtime_ns(paths_state_file());
	if (config_load_full(&fresh) != 0) return -1;
	config_free(&st->cfg);
	st->cfg = fresh;
	st->cfg_stamp = cfg;
	st->state_stamp = state;
	grabit_ui_theme_init(&st->cfg);
	update_banner(st);
	set_refresh_cfg(st);
	return 0;
}

bool set_reload_stale(struct settings_state *st) {
	return stamps_changed(st) && set_reload(st) == 0;
}

static void uri_to_path(const char *in, char *out, size_t cap) {
	if (strncmp(in, "file://", 7) != 0) {
		snprintf(out, cap, "%s", in);
		return;
	}
	in += 7;
	const char *slash = *in == '/' ? NULL : strchr(in, '/');
	if (slash) in = slash;
	size_t n = 0;
	for (; *in && n + 1 < cap; in++) {
		int hi, lo;
		if (in[0] == '%' && (hi = grabit_hex_nybble(in[1])) >= 0 && (lo = grabit_hex_nybble(in[2])) >= 0) {
			out[n++] = (char)(hi * 16 + lo);
			in += 2;
		} else {
			out[n++] = *in;
		}
	}
	out[n] = '\0';
}

void set_toast(struct settings_state *st, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(st->toast, sizeof st->toast, fmt, ap);
	va_end(ap);
	st->toast_until = grabit_now_ms() + SET_TOAST_MS;
	st->toast_label = NULL;
	st->toast_fn = NULL;
	free(st->toast_arg);
	st->toast_arg = NULL;
	set_arm_timer(st);
	ui_window_damage(st->win);
}

void set_ask(struct settings_state *st, const char *label, bool danger, set_toast_action fn,
			 char *arg) {
	free(st->toast_arg);
	st->toast_label = label;
	st->toast_danger = danger;
	st->toast_fn = fn;
	st->toast_arg = arg;
	st->toast_until = grabit_now_ms() + SET_UNDO_TOAST_MS;
	set_arm_timer(st);
}

static bool drop_unknown(struct settings_state *st, const char *key) {
	char err[192];
	log_capture_errors(err, sizeof err);
	int rc = config_remove_key(key);
	log_capture_errors(NULL, 0);
	if (rc != 0) set_toast(st, "%s", err[0] ? err : "could not remove this key");
	return rc == 0;
}

static void remove_unknown(struct settings_state *st, const char *key) {
	if (!drop_unknown(st, key)) return;
	set_toast(st, "Removed %s from config.toml", key);
	set_reload(st);
}

void set_remove_unknown_ask(struct settings_state *st, struct set_row *r) {
	char *key = strdup(r->key);
	if (!key) return;
	set_toast(st, "Remove %s from config.toml?", key);
	set_ask(st, "Remove", true, remove_unknown, key);
}

void set_rename_unknown(struct settings_state *st, struct set_row *r) {
	const char *hint = config_suggest_key(r->key);
	struct set_row *dst = hint ? set_find_row(st, hint) : NULL;
	const char *v = config_get(&st->cfg, r->key);
	if (!dst) return;
	char *key = strdup(r->key), *value = strdup(v ? v : ""), *to = strdup(hint);
	if (key && value && to) {
		set_apply(st, dst, value);
		if (dst->error[0]) {
			set_toast(st, "Could not rename %s: %s", key, dst->error);
			dst->error[0] = '\0';
		} else if (drop_unknown(st, key)) {
			set_toast(st, "Renamed %s to %s", key, to);
			set_reload(st);
		}
	}
	free(key);
	free(value);
	free(to);
}

char *set_resolve_path(const char *path_or_uri) {
	char raw[UI_TEXT_MAX];
	uri_to_path(path_or_uri, raw, sizeof raw);
	return paths_expand_tilde(raw);
}

void set_toast_run(struct settings_state *st) {
	set_toast_action fn = st->toast_fn;
	char *arg = st->toast_arg;
	st->toast_fn = NULL;
	st->toast_arg = NULL;
	if (fn) fn(st, arg);
	free(arg);
}

void set_commit_edit(struct settings_state *st) {
	if (!st->editing) return;
	struct set_page *p = set_current_page(st);
	if (st->focus >= p->n) {
		st->editing = false;
		return;
	}
	struct set_row *r = p->rows[st->focus];
	char val[UI_TEXT_MAX];
	const char *s = st->edit.buf;
	while (*s == ' ')
		s++;
	snprintf(val, sizeof val, "%s", s);
	grabit_rstrip(val, strlen(val));
	set_apply(st, r, val);
	if (!r->error[0]) st->editing = false;
	ui_window_damage(st->win);
}

int settings_state_open(struct settings_state *st, struct grabit_wl_state *wls) {
	*st = (struct settings_state){
		.side_hover = SET_NONE,
		.hover_row = SET_NONE,
		.press_row = SET_NONE,
		.tip_row = SET_NONE,
		.last_click_row = SET_NONE,
		.area = AREA_SIDEBAR,
		.wls = wls,
	};
	if (set_reload(st) != 0) return -1;
	if (settings_build(st) == 0) return 0;
	log_error("settings: out of memory");
	settings_state_close(st);
	return -1;
}

void settings_state_close(struct settings_state *st) {
	set_icons_free(st);
	set_history_free(st);
	free(st->toast_arg);
	free(st->dialog.arg);
	free(st->popup_arg);
	st->popup_arg = NULL;
	set_jobs_free(st);
	set_hist_release(st);
	set_upload_free(st);
	set_tests_free(st);
	settings_free_rows(st);
	config_free(&st->cfg);
}
