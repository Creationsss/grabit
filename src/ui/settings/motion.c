// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/pointer.h"

#include "ui/window.h"
#include "util/util.h"

#include <math.h>

static enum grabit_cursor_kind cursor_for(struct settings_state *st, const struct set_row *r,
										  enum set_part part) {
	if (part == SP_RESET) return GCUR_HAND;
	if (set_inactive_reason(st, r)) return GCUR_DEFAULT;
	switch (part) {
	case SP_MINUS:
		return set_step_enabled(st, r, -1) ? GCUR_HAND : GCUR_DEFAULT;
	case SP_PLUS:
		return set_step_enabled(st, r, 1) ? GCUR_HAND : GCUR_DEFAULT;
	case SP_AUX:
		return r->aux == AUX_SWATCH ? GCUR_DEFAULT : GCUR_HAND;
	case SP_ALT:
	case SP_ALT2:
		return GCUR_HAND;
	case SP_CONTROL:
		return set_row_clicks(r) ? GCUR_HAND : GCUR_TEXT;
	case SP_ROW:
	case SP_LABEL:
		if (r->button) return GCUR_DEFAULT;
		return r->info.kind == CFG_KIND_BOOL || r->info.kind == CFG_KIND_ENUM ? GCUR_HAND
																			  : GCUR_DEFAULT;
	case SP_RESET:
	case SP_NONE:
		break;
	}
	return GCUR_DEFAULT;
}

static void update_tip(struct settings_state *st, size_t row, enum set_part part) {
	if (row == st->tip_row && part == st->tip_part) return;
	set_hide_tip(st);
	st->tip_row = row;
	st->tip_part = part;
	if (!set_tip_text(st, row, part)) return;
	st->tip_at = grabit_now_ms() + SET_TIP_DELAY_MS;
	set_arm_timer(st);
}

void set_on_timer(struct ui_window *w) {
	struct settings_state *st = w->user;
	int64_t now = grabit_now_ms();
	if (st->tip_at && now >= st->tip_at) ui_window_damage(w);
	if (st->icons_state == ICONS_SCANNING && set_icons_poll(st)) ui_window_damage(w);
	if (set_jobs_poll(st)) ui_window_damage(w);
	if (set_history_poll(st)) ui_window_damage(w);
	if (set_upload_poll(st)) ui_window_damage(w);
	if (set_hist_poll_thumbs(st)) ui_window_damage(w);
	if (set_tests_poll(st)) ui_window_damage(w);
	if (st->toast_until && now >= st->toast_until) {
		st->toast_until = 0;
		ui_window_damage(w);
	}
	set_arm_timer(st);
}

static bool drag_text(struct settings_state *st, double x) {
	struct set_row *r = set_focus_row(st);
	if (!st->text_drag || !st->editing || !r) return false;
	struct set_rect c;
	set_part_rect(st, r, SP_CONTROL, &c);
	ui_text_click(&st->edit, x - set_body_x(st) - c.x, set_masked(r), true);
	ui_window_damage(st->win);
	return true;
}

void set_on_motion(struct ui_window *w, double x, double y) {
	struct settings_state *st = w->user;
	double sw = set_sidebar_w(st->view_w);
	size_t side = SET_NONE, row = SET_NONE, item = st->popup_hover;
	enum set_part part = SP_NONE;
	enum grabit_cursor_kind cur = GCUR_DEFAULT;

	if (set_dialog_motion(st, x, y)) return;
	if (st->popup != POPUP_NONE && set_hist_view_shown(st)) {
		size_t hit = set_popup_item_at(st, x - set_body_x(st), y + st->body.offset);
		if (hit == SET_POPUP_PAD_HIT) hit = SET_NONE;
		st->win->content_cursor = hit == SET_NONE ? GCUR_DEFAULT : GCUR_HAND;
		if (hit != st->popup_hover) {
			st->popup_hover = hit;
			ui_window_damage(w);
		}
		return;
	}
	if (set_hist_view_motion(st, x, y)) return;
	if (drag_text(st, x)) return;
	struct set_rect outer, list;
	double px = x - set_body_x(st), py = y + st->body.offset;
	if (st->popup != POPUP_NONE && set_popup_sync(st, &outer, &list) &&
		ui_scroll_motion(w, &st->popup_scroll, list.w - 2,
						 set_rect_contains(&list, px, py) ? px - list.x : -1, py - list.y)) {
		st->win->content_cursor = GCUR_DEFAULT;
		return;
	}
	if (st->body.drag) {
		ui_scroll_motion(w, &st->body, set_body_w(st), x - set_body_x(st), y);
		return;
	}
	bool in_side = x >= 0 && x < sw && y >= 0;
	bool on_bar = ui_scroll_motion(w, &st->side, sw, in_side ? x : -1, y);
	if (st->side.drag) return;
	if (in_side && !on_bar) {
		side = set_side_hit(st, x, y);
		cur = side == SET_SIDE_SEARCH ? GCUR_TEXT : side == SET_NONE ? GCUR_DEFAULT
																	 : GCUR_HAND;
		if (side == SET_SIDE_CLEAR) part = SP_AUX;
	} else if (!in_side) {
		double bx = x - set_body_x(st), by = y + st->body.offset;
		ui_scroll_motion(w, &st->body, set_body_w(st), bx, y);
		size_t hit = set_popup_item_at(st, bx, by);
		if (hit != SET_NONE) {
			if (hit != SET_POPUP_PAD_HIT) item = hit;
			cur = GCUR_HAND;
		} else if (y >= 0) {
			row = set_captured_row(st, bx, by);
			if (row == SET_NONE) row = set_row_at(st, by);
			if (row != SET_NONE) {
				struct set_row *r = set_current_page(st)->rows[row];
				part = set_part_at(st, r, bx, by);
				cur = cursor_for(st, r, part);
				int gc = r->custom ? r->custom->motion(st, r, bx, by) : 0;
				if (gc) cur = gc == 2 ? GCUR_TEXT : GCUR_HAND;
			}
		}
	}
	struct set_page *cp = set_current_page(st);
	for (size_t k = 0; k < cp->n; k++)
		if (cp->rows[k]->custom && k != row) cp->rows[k]->custom->motion(st, NULL, 0, 0);
	bool reset_hot = set_rect_contains(&st->page_reset_btn, x, y) && st->popup == POPUP_NONE;
	if ((st->toast_until && set_rect_contains(&st->toast_btn, x, y)) || reset_hot)
		cur = GCUR_HAND;
	if (reset_hot != st->page_reset_hover) {
		st->page_reset_hover = reset_hot;
		ui_window_damage(w);
	}
	w->content_cursor = cur;
	update_tip(st, side == SET_SIDE_CLEAR ? side : row, part);
	if (side != st->side_hover || row != st->hover_row || part != st->hover_part ||
		item != st->popup_hover) {
		st->side_hover = side;
		st->hover_row = row;
		st->hover_part = part;
		st->popup_hover = item;
		ui_window_damage(w);
	}
}

void set_on_leave(struct ui_window *w) {
	struct settings_state *st = w->user;
	ui_scroll_motion(w, &st->side, 0, -1, -1);
	ui_scroll_motion(w, &st->popup_scroll, 0, -1, -1);
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; i < p->n; i++)
		if (p->rows[i]->custom) p->rows[i]->custom->motion(st, NULL, 0, 0);
	ui_scroll_release(w, &st->side);
	ui_scroll_release(w, &st->body);
	ui_scroll_release(w, &st->popup_scroll);
	st->text_drag = false;
	st->press_row = SET_NONE;
	st->press_part = SP_NONE;
	st->page_reset_hover = false;
	st->dialog.hover = SET_NONE;
	update_tip(st, SET_NONE, SP_NONE);
	st->side_hover = SET_NONE;
	st->hover_row = SET_NONE;
	st->hover_part = SP_NONE;
	ui_window_damage(w);
}

void set_on_scroll(struct ui_window *w, double x, double y, double units) {
	struct settings_state *st = w->user;
	set_hide_tip(st);
	if (st->dialog.open || set_hist_view_shown(st)) return;
	if (x < set_sidebar_w(st->view_w)) {
		ui_scroll_wheel(w, &st->side, units, SET_SIDE_ROW_H * 3.0);
		return;
	}
	struct set_rect d, list;
	double bx = x - set_body_x(st), by = y + st->body.offset;
	if (set_popup_sync(st, &d, &list) && set_rect_contains(&d, bx, by)) {
		double items = st->popup_scroll.offset / SET_POPUP_ITEM_H + units / 10.0;
		items = units > 0 ? ceil(items) : floor(items);
		ui_scroll_to(w, &st->popup_scroll, items * SET_POPUP_ITEM_H);
		return;
	}
	set_close_popup(st);
	ui_scroll_wheel(w, &st->body, units, 60.0);
}
