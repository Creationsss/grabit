// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_input_state.h"

#include "region/window_internal.h"
#include "region/wlr_state.h"

#include <stdint.h>

#include "region/input_state_internal.h"

static const int8_t HANDLE_DX[8] = {-1, 0, 1, 1, 1, 0, -1, -1};
static const int8_t HANDLE_DY[8] = {-1, -1, -1, 0, 1, 1, 1, 0};

static int handle_of(int dx, int dy) {
	for (int i = 0; i < 8; i++)
		if (HANDLE_DX[i] == dx && HANDLE_DY[i] == dy) return i;
	return HANDLE_NONE;
}

void region_handle_points(const struct ro_state *st, int32_t hx[8], int32_t hy[8]) {
	int32_t l = st->sel_x, r = st->sel_x + st->sel_w;
	int32_t t = st->sel_y, b = st->sel_y + st->sel_h;
	for (int i = 0; i < 8; i++) {
		hx[i] = HANDLE_DX[i] < 0 ? l : HANDLE_DX[i] > 0 ? r
														: (l + r) / 2;
		hy[i] = HANDLE_DY[i] < 0 ? t : HANDLE_DY[i] > 0 ? b
														: (t + b) / 2;
	}
}

int region_handle_at(const struct ro_state *st, int32_t x, int32_t y) {
	if (!st->region_locked || !st->has_selection) return HANDLE_NONE;
	int32_t hx[8], hy[8];
	region_handle_points(st, hx, hy);
	double r = HANDLE_RADIUS / region_view_zoom(st);
	for (int i = 0; i < 8; i++) {
		double dx = x - hx[i], dy = y - hy[i];
		if (dx * dx + dy * dy <= r * r) return i;
	}
	return HANDLE_NONE;
}

void region_clamp_move(struct ro_state *st) {
	if (st->bounds.w <= 0 || st->bounds.h <= 0) return;
	if (st->sel_x < st->bounds.x) st->sel_x = st->bounds.x;
	if (st->sel_y < st->bounds.y) st->sel_y = st->bounds.y;
	if (st->sel_x + st->sel_w > st->bounds.x + st->bounds.w)
		st->sel_x = st->bounds.x + st->bounds.w - st->sel_w;
	if (st->sel_y + st->sel_h > st->bounds.y + st->bounds.h)
		st->sel_y = st->bounds.y + st->bounds.h - st->sel_h;
}

void region_apply_handle_drag(struct ro_state *st) {
	int h = st->handle_dragging;
	if (h < 0 || h >= 8) return;
	int32_t l = st->sel_x, r = st->sel_x + st->sel_w;
	int32_t t = st->sel_y, b = st->sel_y + st->sel_h;
	int32_t cx = st->cursor_x, cy = st->cursor_y;
	if (st->bounds.w > 0 && st->bounds.h > 0) {
		cx = i32min(i32max(cx, st->bounds.x), st->bounds.x + st->bounds.w);
		cy = i32min(i32max(cy, st->bounds.y), st->bounds.y + st->bounds.h);
	}
	if (HANDLE_DX[h]) *(HANDLE_DX[h] < 0 ? &l : &r) = cx;
	if (HANDLE_DY[h]) *(HANDLE_DY[h] < 0 ? &t : &b) = cy;
	st->handle_dragging = handle_of(l > r ? -HANDLE_DX[h] : HANDLE_DX[h], t > b ? -HANDLE_DY[h] : HANDLE_DY[h]);
	region_set_sel(st, rect_from_corners(l, t, r, b));
}
