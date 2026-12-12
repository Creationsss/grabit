// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/pointer.h"

#include "ui/window.h"

#include "util/util.h"
#include "wl/cursor.h"
#include "wl/wl.h"

#include <linux/input-event-codes.h>

#include "xdg-shell-client-protocol.h"

static const struct {
	uint32_t edge;
	enum grabit_cursor_kind cursor;
} HIT[] = {
	[UI_HIT_NONE] = {XDG_TOPLEVEL_RESIZE_EDGE_NONE, GCUR_DEFAULT},
	[UI_HIT_CONTENT] = {XDG_TOPLEVEL_RESIZE_EDGE_NONE, GCUR_DEFAULT},
	[UI_HIT_TITLE] = {XDG_TOPLEVEL_RESIZE_EDGE_NONE, GCUR_DEFAULT},
	[UI_HIT_CLOSE] = {XDG_TOPLEVEL_RESIZE_EDGE_NONE, GCUR_HAND},
	[UI_HIT_N] = {XDG_TOPLEVEL_RESIZE_EDGE_TOP, GCUR_RESIZE_N},
	[UI_HIT_S] = {XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM, GCUR_RESIZE_S},
	[UI_HIT_E] = {XDG_TOPLEVEL_RESIZE_EDGE_RIGHT, GCUR_RESIZE_E},
	[UI_HIT_W] = {XDG_TOPLEVEL_RESIZE_EDGE_LEFT, GCUR_RESIZE_W},
	[UI_HIT_NE] = {XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT, GCUR_RESIZE_NE},
	[UI_HIT_NW] = {XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT, GCUR_RESIZE_NW},
	[UI_HIT_SE] = {XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT, GCUR_RESIZE_SE},
	[UI_HIT_SW] = {XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT, GCUR_RESIZE_SW},
};

uint32_t ui_hit_edge(enum ui_hit hit) {
	return HIT[hit].edge;
}

static void set_hover(struct ui_window *w, enum ui_hit hit) {
	bool was_close = w->hover == UI_HIT_CLOSE;
	w->hover = hit;
	if (was_close != (hit == UI_HIT_CLOSE)) ui_window_damage(w);
	grabit_cursor_set_apply(&w->cursor, w->enter_serial,
							hit == UI_HIT_CONTENT ? w->content_cursor : HIT[hit].cursor);
}

static void pointer_moved(struct ui_window *w, wl_fixed_t sx, wl_fixed_t sy) {
	w->cx = wl_fixed_to_double(sx);
	w->cy = wl_fixed_to_double(sy);
	if (w->on_motion) w->on_motion(w, w->cx, w->cy - UI_TITLE_H);
	set_hover(w, ui_frame_hit(w, w->cx, w->cy));
}

static void pointer_enter(void *data, struct wl_pointer *p, uint32_t serial,
						  struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy) {
	(void)p;
	struct ui_window *w = data;
	w->ptr_focused = surface == w->surface;
	if (!w->ptr_focused) return;
	w->enter_serial = serial;
	grabit_cursor_set_invalidate(&w->cursor);
	pointer_moved(w, sx, sy);
}

static void pointer_leave(void *data, struct wl_pointer *p, uint32_t serial,
						  struct wl_surface *surface) {
	(void)p;
	(void)serial;
	(void)surface;
	struct ui_window *w = data;
	if (!w->ptr_focused) return;
	w->ptr_focused = false;
	w->close_armed = false;
	w->content_cursor = GCUR_DEFAULT;
	w->hover = UI_HIT_NONE;
	if (w->on_leave) w->on_leave(w);
}

static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time,
						   wl_fixed_t sx, wl_fixed_t sy) {
	(void)p;
	(void)time;
	struct ui_window *w = data;
	if (w->ptr_focused) pointer_moved(w, sx, sy);
}

static void title_press(struct ui_window *w, uint32_t serial, uint32_t button) {
	if (button == BTN_RIGHT) {
		xdg_toplevel_show_window_menu(w->toplevel, w->wls->seat, serial, (int32_t)w->cx,
									  (int32_t)w->cy);
		return;
	}
	int64_t now = grabit_now_ms();
	if (now - w->title_click_ms < UI_DOUBLE_CLICK_MS) {
		w->title_click_ms = 0;
		if (w->maximized)
			xdg_toplevel_unset_maximized(w->toplevel);
		else
			xdg_toplevel_set_maximized(w->toplevel);
		return;
	}
	w->title_click_ms = now;
	xdg_toplevel_move(w->toplevel, w->wls->seat, serial);
}

static void pointer_button(void *data, struct wl_pointer *p, uint32_t serial,
						   uint32_t time, uint32_t button, uint32_t state) {
	(void)p;
	(void)time;
	struct ui_window *w = data;
	if (!w->ptr_focused || (button != BTN_LEFT && button != BTN_RIGHT)) return;

	if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
		if (w->on_button) w->on_button(w, w->cx, w->cy - UI_TITLE_H, button, false);
		if (!w->close_armed || button != BTN_LEFT) return;
		w->close_armed = false;
		if (w->hover == UI_HIT_CLOSE) w->closed = true;
		ui_window_damage(w);
		return;
	}

	enum ui_hit hit = ui_frame_hit(w, w->cx, w->cy);
	if (hit == UI_HIT_CONTENT) {
		if (w->on_button) w->on_button(w, w->cx, w->cy - UI_TITLE_H, button, true);
		return;
	}
	if (hit == UI_HIT_TITLE) {
		title_press(w, serial, button);
		return;
	}
	if (button != BTN_LEFT) return;
	uint32_t edge = ui_hit_edge(hit);
	if (edge != XDG_TOPLEVEL_RESIZE_EDGE_NONE) {
		xdg_toplevel_resize(w->toplevel, w->wls->seat, serial, edge);
		return;
	}
	if (hit == UI_HIT_CLOSE) {
		w->close_armed = true;
		ui_window_damage(w);
	}
}

static void pointer_axis(void *data, struct wl_pointer *p, uint32_t time,
						 uint32_t axis, wl_fixed_t value) {
	(void)p;
	(void)time;
	struct ui_window *w = data;
	if (!w->ptr_focused || axis != WL_POINTER_AXIS_VERTICAL_SCROLL || !w->on_scroll) return;
	if (ui_frame_hit(w, w->cx, w->cy) != UI_HIT_CONTENT) return;
	w->on_scroll(w, w->cx, w->cy - UI_TITLE_H, wl_fixed_to_double(value));
}

const struct wl_pointer_listener ui_pointer_listener = {
	.enter = pointer_enter,
	.leave = pointer_leave,
	.motion = pointer_motion,
	.button = pointer_button,
	.axis = pointer_axis,
};
