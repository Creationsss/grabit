// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_INTERNAL_H
#define GRABIT_UI_SETTINGS_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pthread.h>
#include <stdatomic.h>
#include <sys/types.h>

#include <cairo/cairo.h>

#include "config/config.h"
#include "history/history.h"
#include "region/keys/keybinds.h"
#include "ui/icons/icons.h"
#include "ui/scroll.h"
#include "ui/settings/types.h"
#include "ui/text.h"

struct ui_window;
struct grabit_wl_state;
struct set_upload_test;
struct set_hist_grid;
struct set_upq;

struct settings_state {
	struct ui_window *win;
	struct grabit_wl_state *wls;
	struct config cfg;
	int64_t cfg_stamp;
	int64_t state_stamp;

	struct set_page all;
	struct set_page pages[SET_MAX_PAGES];
	size_t n_pages;
	struct set_page results;
	size_t page;

	struct ui_text search;
	enum set_area area;
	size_t side_hover;
	struct ui_scroll side;
	struct ui_scroll body;

	size_t focus;
	bool focus_visible;
	bool editing;
	bool text_drag;
	struct ui_text edit;
	int64_t last_click_ms;
	size_t last_click_row;

	size_t hover_row;
	enum set_part hover_part;
	size_t press_row;
	enum set_part press_part;

	enum set_popup popup;
	size_t popup_row;
	size_t popup_hover;
	struct ui_scroll popup_scroll;
	double popup_x;
	double popup_y;
	struct ui_text popup_filter;
	size_t *popup_map;
	size_t popup_map_n;
	size_t popup_map_cap;

	struct ui_icons icons;
	enum set_icons_state icons_state;
	atomic_bool icons_done;
	struct ui_icon_scan *icon_scan;
	pthread_t icons_thread;
	struct set_icon_slot icon_cache[SET_ICON_CACHE];
	size_t icon_cache_next;

	size_t tip_row;
	enum set_part tip_part;
	int64_t tip_at;
	char tip_buf[160];

	char toast[192];
	int64_t toast_until;
	const char *toast_label;
	bool toast_danger;
	set_toast_action toast_fn;
	char *toast_arg;
	struct set_rect toast_btn;
	size_t uploads_page;
	size_t plugins_page;
	size_t upload_page;
	size_t history_page;
	size_t ocr_history_page;
	struct history_list hist;
	struct history_list hist_ocr;
	int64_t hist_stamp;
	pid_t hist_pid;
	char hist_job_name[128];
	pid_t up_pid;
	char up_job_name[128];
	char up_service[64];
	char *up_id;
	char up_labels[SET_MAX_ACTIONS][64];
	struct set_hist_grid *grid;
	struct set_upq *upq;
	struct {
		const char *label;
		set_toast_action fn;
	} popup_acts[SET_MAX_ACTIONS];
	size_t popup_act_n;
	char *popup_arg;
	struct set_plugin_jobs plugin_jobs;
	struct set_upload_test *upload_test;
	struct set_dialog dialog;
	struct {
		struct set_row *row;
		struct keybind_list binds;
	} capture;
	struct set_rect page_reset_btn;
	bool page_reset_hover;

	struct set_change history[SET_HISTORY];
	size_t history_n;
	size_t history_pos;
	bool drag_over;

	char banner[256];
	double view_w;
	double view_h;
};

static inline bool set_masked(const struct set_row *r) {
	return r->info.secret && !r->reveal;
}

int settings_state_open(struct settings_state *st, struct grabit_wl_state *wls);
void settings_state_close(struct settings_state *st);
int set_reload(struct settings_state *st);
bool set_reload_stale(struct settings_state *st);
void set_history_free(struct settings_state *st);
int settings_build(struct settings_state *st);
struct set_row *set_find_row(struct settings_state *st, const char *key);
void settings_free_rows(struct settings_state *st);
void settings_filter(struct settings_state *st);
struct set_page *set_current_page(struct settings_state *st);
const char *set_value(struct settings_state *st, const struct set_row *r);
const char *set_effective(struct settings_state *st, const struct set_row *r);
bool set_is_custom(struct settings_state *st, const struct set_row *r);
bool set_can_reset(struct settings_state *st, const struct set_row *r);
bool set_step_enabled(struct settings_state *st, const struct set_row *r, int dir);
const char *set_inactive_reason(struct settings_state *st, const struct set_row *r);
void set_default_text(const struct set_row *r, char *out, size_t n);
size_t set_page_matches(const struct settings_state *st, size_t page);
size_t set_dd_count(const struct set_row *r);
const char *set_dd_value(const struct set_row *r, size_t i);
const char *set_dd_label(const struct set_row *r, size_t i);
size_t set_dd_index_of(struct settings_state *st, const struct set_row *r);
void set_apply(struct settings_state *st, struct set_row *r, const char *value);
void set_undo(struct settings_state *st);
void set_redo(struct settings_state *st);
size_t set_page_resettable(struct settings_state *st, const struct set_page *p);
void set_reset_page_ask(struct settings_state *st);
void set_toast_run(struct settings_state *st);
void set_ask(struct settings_state *st, const char *label, bool danger, set_toast_action fn,
			 char *arg);
struct set_row *set_submit_row(struct settings_state *st,
							   bool (*fn)(struct settings_state *st, const char *value));
void set_toast(struct settings_state *st, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
int set_push_choice(struct set_row *r, const char *v);
struct set_row *set_new_row(struct settings_state *st, const char *key, const char *label, const char *hint);
int set_page_push(struct set_page *p, struct set_row *r);
struct set_row *set_extra_row(struct settings_state *st, struct set_page *p, const char *key,
							  const char *label, const char *hint);
int set_add_general_rows(struct settings_state *st, struct set_page *p);
int set_add_uploads_rows(struct settings_state *st, struct set_page *p);
int set_add_update_row(struct settings_state *st, struct set_page *p);
int set_build_keybinds(struct settings_state *st, struct set_page *p);
void set_fill_choices(struct settings_state *st, struct set_row *r);
void set_refresh_cfg(struct settings_state *st);
void set_remove_unknown_ask(struct settings_state *st, struct set_row *r);
void set_rename_unknown(struct settings_state *st, struct set_row *r);
char *set_resolve_path(const char *path_or_uri);
bool set_override_file(struct settings_state *st, const struct set_row *r, char *out, size_t n);
const struct set_drop_hint *set_drop_hint(const struct settings_state *st);
void set_commit_edit(struct settings_state *st);
void set_arm_timer(struct settings_state *st);

#endif
