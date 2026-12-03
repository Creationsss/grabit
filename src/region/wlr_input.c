// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "capture/capture.h"
#include "cursor.h"
#include "region/annotate.h"
#include "region/toolbar_internal.h"
#include "region/wlr_input_state.h"
#include "wl/wl.h"

#include <stdint.h>

#include <math.h>

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"

#include "region/input_internal.h"
#include "region/window_internal.h"

bool ginp_frozen_px(const struct ro_state *st, const struct ro_output *o, int32_t *fx,
					int32_t *fy) {
	if (!o || !st->frozen) return false;
	const struct image *img = &st->frozen[o->idx];
	if (!img->bytes || img->stride <= 0 || o->area.w <= 0 || o->area.h <= 0)
		return false;
	double gx = st->cursor_x, gy = st->cursor_y;
	if (st->win && o->vs > 0) {
		gx = o->vx + st->ui_fx * o->scale / o->vs;
		gy = o->vy + st->ui_fy * o->scale / o->vs;
	}
	*fx = (int32_t)floor((gx - o->area.x) * img->width / o->area.w);
	*fy = (int32_t)floor((gy - o->area.y) * img->height / o->area.h);
	return *fx >= 0 && *fy >= 0 && *fx < img->width && *fy < img->height;
}

int ginp_anno_hit_index(const struct ro_state *st, int32_t x, int32_t y) {
	if (!st->out_annos) return -1;
	int32_t slack = (int32_t)ceil(6.0 / region_view_zoom(st));
	for (size_t i = st->out_annos->n; i > 0; i--) {
		if (annotation_hit(&st->out_annos->items[i - 1], x, y, slack))
			return (int)(i - 1);
	}
	return -1;
}

int ginp_anno_corner_at(const struct ro_state *st, int32_t x, int32_t y) {
	const struct annotation *a = region_anno_selected(st);
	if (!a) return -1;
	int mask = annotation_corner_mask(a);
	double r = HANDLE_RADIUS / region_view_zoom(st);
	for (int c = 0; c < 4; c++) {
		if (!(mask & (1 << c))) continue;
		double dx = x - annotation_corner_x(a, c);
		double dy = y - annotation_corner_y(a, c);
		if (dx * dx + dy * dy <= r * r) return c;
	}
	return -1;
}

bool ginp_toolbar_reachable(const struct ro_state *st) {
	return region_editing(st) && !st->dragging && !region_gesture_active(st) &&
		   !st->text_input_active;
}

static void mode_reset(struct ro_state *st, bool locked, bool anno_edit) {
	textsel_exit(st);
	st->region_locked = locked;
	st->anno_edit_mode = anno_edit;
	region_clear_selection(st);
	st->picker_group = TB_NONE;
}

static void enter_mode(struct ro_state *st, bool locked, bool anno_edit) {
	mode_reset(st, locked, anno_edit);
	st->color_picker_open = false;
	st->eyedropper_mode = false;
}

void ginp_mode_enter_region(struct ro_state *st) {
	enter_mode(st, false, false);
}

void ginp_mode_enter_anno_edit(struct ro_state *st) {
	enter_mode(st, true, true);
}

void ginp_mode_enter_text_select(struct ro_state *st) {
	enter_mode(st, true, false);
}

void ginp_mode_select_tool(struct ro_state *st, enum tool_kind t) {
	mode_reset(st, true, false);
	st->current_tool = t;
	const struct tool_group *g = toolbar_group_of_tool(t);
	if (g) st->group_tool[toolbar_group_index(g)] = t;
	st->edit_choices_dirty = true;
}

bool ginp_select_bounds_if_empty(struct ro_state *st) {
	if (!st->has_selection && st->bounds.w > 0 && st->bounds.h > 0) {
		st->sel_x = st->bounds.x;
		st->sel_y = st->bounds.y;
		st->sel_w = st->bounds.w;
		st->sel_h = st->bounds.h;
		st->has_selection = true;
	}
	return st->has_selection;
}

int ginp_pick_cursor(const struct ro_state *st) {
	int32_t abs_x = st->cursor_x, abs_y = st->cursor_y;
	int32_t ux = st->ui_x, uy = st->ui_y;
	int wk = region_window_cursor(st);
	if (wk >= 0) return wk;
	if (st->tb_dragging) return RCUR_MOVE;
	if (st->picker_group != TB_NONE) {
		int val;
		if (region_tool_picker_hit(st, ux, uy, &val) != TP_NONE)
			return RCUR_HAND;
	}
	int tk = textsel_cursor(st);
	if (tk >= 0) return tk;
	if (ginp_toolbar_reachable(st) && region_toolbar_contains(st, ux, uy)) {
		enum tb_action a = region_toolbar_hit(st, ux, uy);
		return a != TB_NONE ? RCUR_HAND : RCUR_MOVE;
	}
	if (st->region_locked) {
		if (st->moving_region) return RCUR_MOVE;
		if (st->handle_dragging >= 0 && st->handle_dragging < 8)
			return RCUR_RESIZE0 + st->handle_dragging;
		if (st->eyedropper_mode) return RCUR_CROSS;
		int h = region_handle_at(st, abs_x, abs_y);
		if (h != HANDLE_NONE) return RCUR_RESIZE0 + h;
		if (st->anno_edit_mode) {
			bool grab = region_anno_dragging(st) ||
						ginp_anno_corner_at(st, abs_x, abs_y) >= 0 ||
						ginp_anno_hit_index(st, abs_x, abs_y) >= 0;
			return grab ? RCUR_MOVE : RCUR_DEFAULT;
		}
		if ((st->ctrl_held || !region_editing(st)) &&
			region_inside_selection(st, abs_x, abs_y))
			return RCUR_MOVE;
		if (!region_editing(st)) return RCUR_CROSS;
		if (tool_types_text(st->current_tool)) return RCUR_TEXT;
		return RCUR_DEFAULT;
	}
	return RCUR_CROSS;
}

static struct wl_cursor *kind_cursor(const struct ro_state *st, int kind) {
	struct wl_cursor *c = NULL;
	switch (kind) {
	case RCUR_CROSS:
		return st->cursor;
	case RCUR_TEXT:
		c = st->cursor_text;
		break;
	case RCUR_MOVE:
		c = st->cursor_move;
		break;
	case RCUR_HAND:
		c = st->cursor_hand;
		break;
	case RCUR_DEFAULT:
		c = st->cursor_default;
		break;
	default:
		c = st->cursor_resize[kind - RCUR_RESIZE0];
		break;
	}
	if (!c) c = st->cursor_default;
	return c ? c : st->cursor;
}

void ginp_refresh_cursor(struct ro_state *st) {
	if (!st->pointer || !st->cursor_on) return;
	int want = ginp_pick_cursor(st);
	if (want == st->current_cursor_kind) return;
	st->current_cursor_kind = want;
	if (st->last_cursor_serial == 0) return;
	ginp_apply_cursor(st, st->last_cursor_serial, want);
}

void ginp_lock_or_finish(struct ro_state *st) {
	bool keep = st->confirm_mode ||
				(region_editing(st) && (!st->edit_instant || st->win));
	if (keep) {
		st->region_locked = true;
		ginp_refresh_cursor(st);
	} else {
		st->finished = true;
	}
}

void ginp_apply_cursor(struct ro_state *st, uint32_t serial, int kind) {
	if (!st->pointer) return;
	if (st->cursor_shape) {
		static const uint32_t shapes[] = {
			[RCUR_CROSS] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR,
			[RCUR_TEXT] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT,
			[RCUR_DEFAULT] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT,
			[RCUR_MOVE] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE,
			[RCUR_HAND] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
			[RCUR_RESIZE0 + 0] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE,
			[RCUR_RESIZE0 + 1] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE,
			[RCUR_RESIZE0 + 2] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE,
			[RCUR_RESIZE0 + 3] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE,
			[RCUR_RESIZE0 + 4] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE,
			[RCUR_RESIZE0 + 5] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE,
			[RCUR_RESIZE0 + 6] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE,
			[RCUR_RESIZE0 + 7] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE,
		};
		wp_cursor_shape_device_v1_set_shape(st->cursor_shape, serial, shapes[kind]);
		return;
	}
	grabit_cursor_apply(st->pointer, serial, st->cursor_surface, kind_cursor(st, kind),
						st->cursor_on->scale);
}

void ginp_slider_set_width_from_cursor(struct ro_state *st, bool record) {
	int32_t sx, sy, sw, sh;
	region_toolbar_slider_rect(st, &sx, &sy, &sw, &sh);
	(void)sy;
	(void)sh;
	double frac = sw > 0 ? (double)(st->ui_x - sx) / (double)sw : 0;
	if (frac < 0) frac = 0;
	if (frac > 1) frac = 1;
	int32_t lo, hi;
	region_slider_range(st, &lo, &hi);
	region_apply_slider(st, lo + (int32_t)(frac * (hi - lo) + 0.5), record);
}
