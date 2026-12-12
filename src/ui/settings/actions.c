// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/input.h"

#include "clipboard/clipboard.h"
#include "ui/settings/grid/grid.h"
#include "ui/window.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct set_row *set_focus_row(struct settings_state *st) {
	struct set_page *p = set_current_page(st);
	return st->focus < p->n ? p->rows[st->focus] : NULL;
}

void set_close_popup(struct settings_state *st) {
	if (st->popup == POPUP_NONE) return;
	st->popup = POPUP_NONE;
	free(st->popup_arg);
	st->popup_arg = NULL;
	ui_window_damage(st->win);
}

bool set_tip_visible(const struct settings_state *st) {
	return st->tip_at && grabit_now_ms() >= st->tip_at;
}

static void sooner(int64_t *due, int64_t at) {
	if (at && (!*due || at < *due)) *due = at;
}

void set_arm_timer(struct settings_state *st) {
	int64_t now = grabit_now_ms();
	int64_t due = st->tip_at > now ? st->tip_at : 0;
	sooner(&due, st->toast_until);
	if (st->icons_state == ICONS_SCANNING) sooner(&due, now + 50);
	if (st->plugin_jobs.pid > 0 || st->upload_test || st->hist_pid > 0 || st->up_pid > 0)
		sooner(&due, now + SET_JOB_POLL_MS);
	if (set_upload_busy(st)) sooner(&due, now + 80);
	if (set_hist_busy(st)) sooner(&due, now + (set_hist_playing(st) ? 500 / GRID_PLAY_FPS : 60));
	if (!due) {
		ui_window_set_timer(st->win, -1);
		return;
	}
	int64_t left = due - grabit_now_ms();
	ui_window_set_timer(st->win, left < 0 ? 0 : (int)left);
}

void set_hide_tip(struct settings_state *st) {
	if (set_tip_visible(st)) ui_window_damage(st->win);
	st->tip_at = 0;
	set_arm_timer(st);
}

void set_reveal_focus(struct settings_state *st) {
	struct set_row *r = set_focus_row(st);
	if (!r) return;
	set_layout(st);
	ui_scroll_set(&st->body, set_content_h(st), st->view_h);
	double head = r->section_head ? SET_SECTION_H : 0;
	ui_scroll_reveal(st->win, &st->body, r->y - 8 - head, r->h + 16 + head);
}

void set_popup_reveal(struct settings_state *st) {
	struct set_rect d, list;
	if (set_popup_sync(st, &d, &list))
		ui_scroll_reveal(st->win, &st->popup_scroll,
						 (double)st->popup_hover * SET_POPUP_ITEM_H, SET_POPUP_ITEM_H);
}

static size_t popup_index_of(const struct settings_state *st, size_t choice) {
	for (size_t i = 0; i < st->popup_map_n; i++)
		if (st->popup_map[i] == choice) return i;
	return 0;
}

static void open_popup(struct settings_state *st, enum set_popup kind, size_t row) {
	st->popup = kind;
	st->popup_row = row;
	st->popup_scroll = (struct ui_scroll){0};
	struct set_row *r = set_current_page(st)->rows[row];
	ui_text_set(&st->popup_filter, "");
	st->popup_hover = SET_NONE;
	if (kind == POPUP_SELECT) {
		set_icons_ensure(st, r, true);
		size_t cur = set_dd_index_of(st, r);
		set_popup_refilter(st);
		st->popup_hover = popup_index_of(st, cur);
		set_popup_reveal(st);
	}
	set_hide_tip(st);
	ui_window_damage(st->win);
}

void set_open_menu(struct settings_state *st, size_t row, double bx, double by) {
	st->popup_x = bx;
	st->popup_y = by;
	open_popup(st, POPUP_MENU, row);
}

void set_add_action(struct settings_state *st, const char *label, set_toast_action fn) {
	if (st->popup_act_n == SET_MAX_ACTIONS) return;
	st->popup_acts[st->popup_act_n].label = label;
	st->popup_acts[st->popup_act_n++].fn = fn;
}

void set_open_actions(struct settings_state *st, size_t row, double bx, double by, char *arg) {
	set_close_popup(st);
	st->popup_x = bx;
	st->popup_y = by;
	open_popup(st, POPUP_ACTIONS, row);
	st->popup_arg = arg;
	st->popup_act_n = 0;
}

void set_begin_edit(struct settings_state *st, struct set_row *r) {
	if (st->editing) return;
	ui_text_set(&st->edit, set_effective(st, r));
	ui_text_select_all(&st->edit);
	st->editing = true;
	ui_window_damage(st->win);
}

void set_cancel_edit(struct settings_state *st) {
	if (!st->editing) return;
	st->editing = false;
	struct set_row *r = set_focus_row(st);
	if (r) r->error[0] = '\0';
	ui_window_damage(st->win);
}

bool set_leave_edit(struct settings_state *st) {
	if (!st->editing) return true;
	set_commit_edit(st);
	return !st->editing;
}

void set_step_int(struct settings_state *st, struct set_row *r, int dir, bool big) {
	if (!set_step_enabled(st, r, dir)) return;
	const char *cur = set_effective(st, r);
	bool is_auto = !cur[0] || strcmp(cur, "auto") == 0;
	long v = is_auto ? r->info.lo : strtol(cur, NULL, 10);
	long n = is_auto ? r->info.lo : v + (long)dir * (big ? 10 : 1);
	if (n < r->info.lo) {
		if (r->info.allow_auto && v <= r->info.lo) {
			set_apply(st, r, "auto");
			return;
		}
		n = r->info.lo;
	}
	if (n > r->info.hi) n = r->info.hi;
	char buf[32];
	snprintf(buf, sizeof buf, "%ld", n);
	set_apply(st, r, buf);
}

void set_step_enum(struct settings_state *st, struct set_row *r, int dir) {
	set_icons_ensure(st, r, true);
	size_t n = set_dd_count(r);
	size_t i = set_dd_index_of(st, r);
	if (dir < 0 ? i == 0 : i + 1 >= n) return;
	set_apply(st, r, set_dd_value(r, dir < 0 ? i - 1 : i + 1));
}

void set_toggle(struct settings_state *st, struct set_row *r) {
	bool on = strcmp(set_effective(st, r), "true") == 0;
	set_apply(st, r, on ? "false" : "true");
}

void set_activate(struct settings_state *st, size_t row) {
	struct set_row *r = set_current_page(st)->rows[row];
	if (r->action) {
		r->action(st, r);
		return;
	}
	if (set_inactive_reason(st, r)) return;
	switch (r->info.kind) {
	case CFG_KIND_BOOL:
		set_toggle(st, r);
		break;
	case CFG_KIND_ENUM:
		open_popup(st, POPUP_SELECT, row);
		break;
	case CFG_KIND_INT:
	case CFG_KIND_TEXT:
	case CFG_KIND_KEYBIND:
		set_begin_edit(st, r);
		break;
	}
}

void set_popup_choose(struct settings_state *st, size_t idx) {
	if (idx >= set_popup_count(st) || !set_popup_enabled(st, idx)) return;
	struct set_row *r = set_current_page(st)->rows[st->popup_row];
	enum set_popup kind = st->popup;
	size_t choice = set_popup_choice(st, idx);
	if (kind == POPUP_ACTIONS) {
		set_toast_action fn = st->popup_acts[idx].fn;
		char *arg = st->popup_arg ? st->popup_arg : strdup(st->popup_acts[idx].label);
		st->popup_arg = NULL;
		set_close_popup(st);
		if (fn && arg) fn(st, arg);
		free(arg);
		return;
	}
	set_close_popup(st);
	if (kind == POPUP_SELECT) {
		set_apply(st, r, set_dd_value(r, choice));
	} else if (idx == MENU_RESET) {
		st->editing = false;
		set_apply(st, r, NULL);
	} else if (idx == MENU_COPY_KEY) {
		clipboard_set_text(r->once ? r->once : r->key);
	}
}

void set_select_page(struct settings_state *st, size_t i) {
	if (i >= st->n_pages) return;
	bool searching = st->search.len > 0;
	if (i == st->page && !searching) return;
	if (!set_leave_edit(st)) return;
	set_close_popup(st);
	set_capture_end(st, false);
	if (searching) ui_text_set(&st->search, "");
	st->page = i;
	st->focus = 0;
	st->body.offset = 0;
	st->hover_row = SET_NONE;
	ui_window_damage(st->win);
}

void set_search_changed(struct settings_state *st) {
	settings_filter(st);
	st->focus = 0;
	st->body.offset = 0;
	st->hover_row = SET_NONE;
	set_close_popup(st);
	ui_window_damage(st->win);
}
