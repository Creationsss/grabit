// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/toolbar_internal.h"

#include "region/wlr_input_state.h"
#include "ui/window.h"
#include "wl/wl.h"

#include <stdbool.h>
#include <stddef.h>

static int toolbar_row_of(enum tb_action act) {
	return act >= TB_SWATCH_0 && act <= TB_CANCEL;
}

bool region_toolbar_style_slot(const struct ro_state *st, enum tb_action act) {
	return st->ts.on && act >= TB_SWATCH_0 && act <= TB_WIDTH_SLIDER;
}

static int32_t toolbar_btn_w(enum tb_action act) {
	if (act >= TB_SWATCH_0 && act <= TB_SWATCH_5) return 26;
	if (act == TB_COLOR_CURRENT) return 28;
	if (act == TB_WIDTH_SLIDER) return TB_SLIDER_W;
	return TB_BTN_W;
}

static int32_t section_gap_before(enum tb_action act) {
	if (act == TB_TOOL_LINES || act == TB_TEXT_SELECT || act == TB_SAVE) return 12;
	if (act == TB_UNDO || act == TB_POPOUT || act == TB_CANCEL) return 10;
	return 2;
}

static int32_t row_x(int row, enum tb_action stop) {
	int32_t x = 0;
	bool first = true;
	for (int i = 0; i < TB_BTN_COUNT; i++) {
		enum tb_action a = (enum tb_action)i;
		if (toolbar_row_of(a) != row) continue;
		if (!first) x += section_gap_before(a);
		if (a == stop) return x;
		x += toolbar_btn_w(a);
		first = false;
	}
	return x;
}

static int32_t tb_total_w(void) {
	return i32max(row_x(0, TB_NONE), row_x(1, TB_NONE)) + TB_PAD * 2;
}

static int32_t tb_total_h(const struct ro_state *st) {
	int32_t h = TB_PAD + TB_BTN_H + TB_ROW_GAP + TB_BTN_H_OPT + TB_PAD;
	return st->ts.on ? h + TB_STATUS_H : h;
}

void region_toolbar_size(const struct ro_state *st, int32_t *w, int32_t *h) {
	*w = tb_total_w();
	*h = tb_total_h(st);
}

struct rect toolbar_btn_rect_local(enum tb_action act, int32_t tw) {
	int row = toolbar_row_of(act);
	return (struct rect){(tw - row_x(row, TB_NONE)) / 2 + row_x(row, act),
						 row ? TB_PAD + TB_BTN_H + TB_ROW_GAP : TB_PAD, toolbar_btn_w(act),
						 row ? TB_BTN_H_OPT : TB_BTN_H};
}

static bool tb_attaching(const struct ro_state *st) {
	return !st->win && st->tb_place == TB_PLACE_ATTACH && st->has_selection && !st->tb_out &&
		   !st->dragging && !st->moving_region && st->handle_dragging == HANDLE_NONE;
}

bool region_toolbar_visible(const struct ro_state *st) {
	if (st->win) return true;
	if (st->tb_place != TB_PLACE_ATTACH) return true;
	if (st->tb_out || st->tb_moved) return true;
	if (st->has_selection) return tb_attaching(st);
	return st->region_locked;
}

static const struct grabit_output *toolbar_output(const struct ro_state *st) {
	if (st->win && st->n_outs > 0) return st->outs[0].go;
	if (st->tb_out) return st->tb_out;
	if (tb_attaching(st)) {
		const struct grabit_output *o =
			grabit_wl_output_at(st->wls, st->sel_x + st->sel_w / 2,
								st->sel_y + st->sel_h / 2);
		if (o) return o;
	}
	return grabit_wl_primary_output(st->wls);
}

const struct grabit_output *region_toolbar_rect(const struct ro_state *st, struct rect *r) {
	const struct grabit_output *o = region_toolbar_visible(st) ? toolbar_output(st) : NULL;
	if (!o) {
		*r = (struct rect){0};
		return NULL;
	}
	int32_t tw = tb_total_w(), th = tb_total_h(st);
	struct rect b = st->ui_bounds;
	if (st->tb_moved) {
		if (st->tb_lock && !st->win) grabit_output_rect(st->tb_lock, &b);
		*r = rect_clamp_into((struct rect){st->tb_x, st->tb_y, tw, th}, b);
	} else if (tb_attaching(st)) {
		grabit_output_rect(o, &b);
		int32_t ty = st->sel_y + st->sel_h + TB_GAP;
		int32_t above = st->sel_y - th - TB_GAP;
		if (ty + th > b.y + b.h && above >= b.y) ty = above;
		*r = rect_clamp_into((struct rect){st->sel_x + (st->sel_w - tw) / 2, ty, tw, th}, b);
	} else {
		*r = (struct rect){o->x + (o->logical_width - tw) / 2, o->y + (st->win ? UI_TITLE_H : 0) + TB_GAP, tw, th};
	}
	return o;
}

bool region_toolbar_popup_pos(const struct ro_state *st, enum tb_action anchor,
							  int32_t pw, int32_t place_h, int32_t gap,
							  int32_t *out_x, int32_t *out_y) {
	struct rect t;
	const struct grabit_output *o = region_toolbar_rect(st, &t);
	if (!o) return false;
	struct rect btn = toolbar_btn_rect_local(anchor, t.w);
	int32_t want_x = t.x + btn.x + btn.w / 2 - pw / 2;
	struct rect b = st->ui_bounds;
	if (st->tb_lock && !st->win)
		grabit_output_rect(st->tb_lock, &b);
	else if (tb_attaching(st))
		grabit_output_rect(o, &b);
	if (want_x < b.x + 8) want_x = b.x + 8;
	if (want_x + pw > b.x + b.w - 8) want_x = b.x + b.w - 8 - pw;
	int32_t want_y = t.y - gap - place_h;
	if (want_y < b.y + 8) want_y = t.y + t.h + gap;
	*out_x = want_x;
	*out_y = want_y;
	return true;
}

void region_toolbar_slider_span(const struct ro_state *st, int32_t *out_x, int32_t *out_w) {
	struct rect t;
	if (!region_toolbar_rect(st, &t)) {
		*out_x = *out_w = 0;
		return;
	}
	struct rect btn = toolbar_btn_rect_local(TB_WIDTH_SLIDER, t.w);
	*out_x = t.x + btn.x + 10;
	*out_w = btn.w - 20;
}

bool region_toolbar_style_rect(const struct ro_state *st, struct rect *out) {
	struct rect t;
	if (!region_toolbar_rect(st, &t)) return false;
	struct rect a = toolbar_btn_rect_local(TB_SWATCH_0, t.w), b = toolbar_btn_rect_local(TB_WIDTH_SLIDER, t.w);
	*out = (struct rect){t.x + a.x, t.y + a.y, b.x + b.w - a.x, a.h};
	return true;
}

bool region_toolbar_contains(const struct ro_state *st, int32_t abs_x, int32_t abs_y) {
	struct rect t;
	return region_toolbar_rect(st, &t) && rect_contains(t, abs_x, abs_y);
}

enum tb_action region_toolbar_hit(const struct ro_state *st,
								  int32_t abs_x, int32_t abs_y) {
	static struct rect cache[TB_BTN_COUNT];
	static int32_t cache_tw = -1;
	struct rect t;
	if (!region_toolbar_rect(st, &t)) return TB_NONE;
	if (t.w != cache_tw) {
		for (int i = 0; i < TB_BTN_COUNT; i++)
			cache[i] = toolbar_btn_rect_local((enum tb_action)i, t.w);
		cache_tw = t.w;
	}
	for (int i = 0; i < TB_BTN_COUNT; i++)
		if (!region_toolbar_style_slot(st, (enum tb_action)i) && rect_contains(cache[i], abs_x - t.x, abs_y - t.y))
			return (enum tb_action)i;
	return TB_NONE;
}
