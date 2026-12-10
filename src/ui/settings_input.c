// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings_pointer.h"

#include "ui/window.h"
#include "util/util.h"
#include "wl/xkb.h"

#include <linux/input-event-codes.h>

static void record_binding(struct settings_state *st, struct set_row *r) {
	set_close_popup(st);
	if (!set_leave_edit(st)) return;
	set_capture_start(st, r);
}

bool set_row_clicks(const struct set_row *r) {
	return r->button || r->info.kind == CFG_KIND_BOOL || r->info.kind == CFG_KIND_ENUM;
}

static void sidebar_press(struct settings_state *st, double x, double y) {
	double sw = set_sidebar_w(st->view_w);
	if (ui_scroll_press(st->win, &st->side, sw, x, y)) return;
	size_t hit = set_side_hit(st, x, y);
	if (hit == SET_NONE || !set_leave_edit(st)) return;
	if (hit == SET_SIDE_CLEAR) {
		ui_text_set(&st->search, "");
		set_search_changed(st);
		st->area = AREA_SEARCH;
	} else if (hit == SET_SIDE_SEARCH) {
		bool extend = st->area == AREA_SEARCH && (ui_window_mods(st->win) & KB_MOD_SHIFT);
		st->area = AREA_SEARCH;
		ui_text_click(&st->search, x - SET_PAD, false, extend);
	} else {
		st->area = AREA_SIDEBAR;
		set_select_page(st, hit);
	}
	ui_window_damage(st->win);
}

static bool popup_press(struct settings_state *st, double bx, double by, uint32_t button) {
	if (st->popup == POPUP_NONE) return false;
	struct set_rect outer, list;
	if (button == BTN_LEFT && set_popup_sync(st, &outer, &list) && set_rect_contains(&list, bx, by) &&
		ui_scroll_press(st->win, &st->popup_scroll, list.w - 2, bx - list.x, by - list.y))
		return true;
	size_t item = set_popup_item_at(st, bx, by);
	struct set_rect d;
	if (item == SET_POPUP_PAD_HIT && set_popup_filtered(st) && set_popup_rect(st, &d, NULL) &&
		by < d.y + SET_POPUP_FILTER_H) {
		ui_text_click(&st->popup_filter, bx - d.x - 6, false,
					  (ui_window_mods(st->win) & KB_MOD_SHIFT) != 0);
		ui_window_damage(st->win);
		return true;
	}
	if (item == SET_NONE)
		set_close_popup(st);
	else if (item != SET_POPUP_PAD_HIT && button == BTN_LEFT)
		set_popup_choose(st, item);
	return true;
}

size_t set_captured_row(struct settings_state *st, double bx, double by) {
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; i < p->n; i++)
		if (p->rows[i]->custom && p->rows[i]->custom->capture &&
			p->rows[i]->custom->capture(st, p->rows[i], bx, by))
			return i;
	return SET_NONE;
}

struct set_row *set_drop_row(struct settings_state *st, bool paste) {
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; p != &st->results && i < p->n; i++) {
		const struct set_custom *c = p->rows[i]->custom;
		if (c && (paste ? c->paste != NULL : c->drop != NULL)) return p->rows[i];
	}
	return NULL;
}

static bool is_double_click(struct settings_state *st, size_t row) {
	int64_t now = grabit_now_ms();
	bool dbl = st->last_click_row == row && now - st->last_click_ms < UI_DOUBLE_CLICK_MS;
	st->last_click_ms = dbl ? 0 : now;
	st->last_click_row = row;
	return dbl;
}

static void field_press(struct settings_state *st, struct set_row *r, size_t row, double bx,
						bool same_field) {
	struct set_rect c;
	set_part_rect(st, r, SP_CONTROL, &c);
	bool shift = (ui_window_mods(st->win) & KB_MOD_SHIFT) != 0;
	set_begin_edit(st, r);
	ui_text_click(&st->edit, bx - c.x, set_masked(r), same_field && shift);
	if (is_double_click(st, row) && same_field)
		ui_text_select_word(&st->edit);
	else
		st->text_drag = true;
}

static void body_press(struct settings_state *st, double x, double y, uint32_t button) {
	double bx = x - set_body_x(st), by = y + st->body.offset;
	if (popup_press(st, bx, by, button)) return;
	if (button == BTN_LEFT &&
		ui_scroll_press(st->win, &st->body, set_body_w(st), bx, y))
		return;
	set_layout(st);
	size_t row = set_captured_row(st, bx, by);
	if (row == SET_NONE) row = set_row_at(st, by);
	if (row == SET_NONE) {
		set_leave_edit(st);
		return;
	}
	struct set_row *r = set_current_page(st)->rows[row];
	if (r->custom) {
		if (!set_leave_edit(st)) return;
		st->area = AREA_BODY;
		st->focus = row;
		r->custom->press(st, r, bx, by, button);
		ui_window_damage(st->win);
		return;
	}
	enum set_part part = set_part_at(st, r, bx, by);
	bool here = st->editing && st->focus == row;
	bool same_field = here && part == SP_CONTROL;
	if (here && part == SP_RESET && button == BTN_LEFT) set_cancel_edit(st);
	bool keep = same_field || (here && part == SP_AUX && r->aux == AUX_EYE) ||
				(here && part == SP_RESET && button == BTN_RIGHT);
	if (!keep && !set_leave_edit(st)) return;

	st->area = AREA_BODY;
	st->focus = row;
	if (button == BTN_RIGHT) {
		set_open_menu(st, row, bx, by);
		return;
	}
	st->press_row = row;
	st->press_part = part;
	if (part != SP_RESET && set_inactive_reason(st, r)) {
		ui_window_damage(st->win);
		return;
	}
	bool big = (ui_window_mods(st->win) & KB_MOD_SHIFT) != 0;
	switch (part) {
	case SP_RESET:
		set_apply(st, r, NULL);
		break;
	case SP_MINUS:
		set_step_int(st, r, -1, big);
		break;
	case SP_PLUS:
		set_step_int(st, r, 1, big);
		break;
	case SP_AUX:
		if (r->aux == AUX_EYE) r->reveal = !r->reveal;
		if (r->aux == AUX_RECORD) {
			record_binding(st, r);
			st->press_row = SET_NONE;
		}
		break;
	case SP_ALT:
	case SP_ALT2:
		r->alt[part - SP_ALT].action(st, r);
		break;
	case SP_CONTROL:
		if (set_row_clicks(r))
			set_activate(st, row);
		else
			field_press(st, r, row, bx, same_field);
		break;
	case SP_ROW:
	case SP_LABEL:
		if (!r->button) set_activate(st, row);
		break;
	case SP_NONE:
		break;
	}
	ui_window_damage(st->win);
}

void set_on_button(struct ui_window *w, double x, double y, uint32_t button, bool pressed) {
	struct settings_state *st = w->user;
	set_hide_tip(st);
	if (set_capture_button(st, button, pressed)) return;
	if (set_dialog_press(st, x, y, button, pressed)) return;
	if (pressed && st->popup != POPUP_NONE && set_hist_view_shown(st)) {
		popup_press(st, x - set_body_x(st), y + st->body.offset, button);
		return;
	}
	if (set_hist_view_press(st, x, y, button, pressed)) return;
	if (!pressed) {
		st->text_drag = false;
		ui_scroll_release(w, &st->side);
		ui_scroll_release(w, &st->body);
		ui_scroll_release(w, &st->popup_scroll);
		if (st->press_row != SET_NONE) {
			st->press_row = SET_NONE;
			ui_window_damage(w);
		}
		return;
	}
	if (st->focus_visible) ui_window_damage(w);
	st->focus_visible = false;
	if (button == BTN_LEFT && st->toast_until && set_rect_contains(&st->toast_btn, x, y)) {
		set_toast_run(st);
		return;
	}
	if (button == BTN_LEFT && set_rect_contains(&st->page_reset_btn, x, y)) {
		set_close_popup(st);
		if (!set_leave_edit(st)) set_cancel_edit(st);
		set_reset_page_ask(st);
		return;
	}
	if (x < set_sidebar_w(st->view_w)) {
		set_close_popup(st);
		if (button == BTN_LEFT) sidebar_press(st, x, y);
	} else {
		body_press(st, x, y, button);
	}
}
