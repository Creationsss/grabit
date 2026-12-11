// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/window_internal.h"

#include "region/input/internal.h"
#include "region/input/state.h"
#include "region/keys/keybinds.h"

#include <math.h>

#include <linux/input-event-codes.h>

#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"

static const int HANDLE[] = {
	[UI_HIT_N] = HANDLE_N,
	[UI_HIT_S] = HANDLE_S,
	[UI_HIT_E] = HANDLE_E,
	[UI_HIT_W] = HANDLE_W,
	[UI_HIT_NE] = HANDLE_NE,
	[UI_HIT_NW] = HANDLE_NW,
	[UI_HIT_SE] = HANDLE_SE,
	[UI_HIT_SW] = HANDLE_SW,
};

static void region_window_canvas(const struct ro_state *st, struct rect *out) {
	const struct ro_window *win = st->win;
	int32_t tw, th;
	region_toolbar_size(st, &tw, &th);
	int32_t top = UI_TITLE_H + 2 * TB_GAP + th;
	int32_t w = win->frame.width - 2 * RWIN_PAD;
	int32_t h = win->frame.height - top - RWIN_PAD;
	*out = (struct rect){RWIN_PAD, top, w > 1 ? w : 1, h > 1 ? h : 1};
}

static double fit_zoom(const struct ro_state *st, const struct rect *area) {
	struct rect c;
	region_window_canvas(st, &c);
	if (area->w <= 0 || area->h <= 0) return 1.0;
	double z = fmin((double)c.w / area->w, (double)c.h / area->h);
	if (z > 1.0) z = 1.0;
	return z < RWIN_ZOOM_MIN ? RWIN_ZOOM_MIN : z;
}

static double clamp_pan(double pan, int32_t lo, int32_t len, double half) {
	if (len <= 2.0 * half) return lo + len / 2.0;
	if (pan < lo + half) return lo + half;
	if (pan > lo + len - half) return lo + len - half;
	return pan;
}

void region_window_view(struct ro_output *o) {
	struct ro_state *st = o->st;
	struct ro_window *win = st->win;
	if (!win) return;
	struct rect c;
	region_window_canvas(st, &c);
	if (win->fit) win->zoom = fit_zoom(st, &o->area);
	double z = win->zoom;
	win->pan_x = clamp_pan(win->pan_x, o->area.x, o->area.w, c.w / (2.0 * z));
	win->pan_y = clamp_pan(win->pan_y, o->area.y, o->area.h, c.h / (2.0 * z));
	double ccx = c.x + c.w / 2.0, ccy = c.y + c.h / 2.0;
	o->vs = z * o->scale;
	o->vx = win->pan_x - ccx / z;
	o->vy = win->pan_y - ccy / z;
}

void region_window_cursor_from_ui(struct ro_state *st) {
	struct ro_output *o = region_window_out(st);
	if (!st->win || !o || o->vs <= 0) return;
	st->cursor_x = (int32_t)floor(o->vx + st->ui_fx * o->scale / o->vs);
	st->cursor_y = (int32_t)floor(o->vy + st->ui_fy * o->scale / o->vs);
}

double region_view_zoom(const struct ro_state *st) {
	return st->win ? st->win->zoom : 1.0;
}

static void view_changed(struct ro_state *st) {
	struct ro_output *o = region_window_out(st);
	if (!o) return;
	region_window_view(o);
	if (st->cursor_seen) region_window_cursor_from_ui(st);
	ginp_refresh_cursor(st);
	region_render_request_redraw_all(st);
}

void region_window_zoom_to(struct ro_state *st, double zoom, int32_t ux, int32_t uy) {
	struct ro_window *win = st->win;
	if (!win) return;
	struct rect c;
	region_window_canvas(st, &c);
	if (ux < c.x || uy < c.y || ux >= c.x + c.w || uy >= c.y + c.h) {
		ux = c.x + c.w / 2;
		uy = c.y + c.h / 2;
	}
	double ccx = c.x + c.w / 2.0, ccy = c.y + c.h / 2.0;
	double z = win->zoom;
	double gx = (ux - ccx) / z + win->pan_x;
	double gy = (uy - ccy) / z + win->pan_y;
	if (zoom < RWIN_ZOOM_MIN) zoom = RWIN_ZOOM_MIN;
	if (zoom > RWIN_ZOOM_MAX) zoom = RWIN_ZOOM_MAX;
	win->zoom = zoom;
	win->fit = false;
	win->pan_x = gx - (ux - ccx) / zoom;
	win->pan_y = gy - (uy - ccy) / zoom;
	view_changed(st);
}

void region_window_zoom_at(struct ro_state *st, double factor, int32_t ux, int32_t uy) {
	if (!st->win) return;
	region_window_zoom_to(st, st->win->zoom * factor, ux, uy);
}

void region_window_fit(struct ro_state *st) {
	if (!st->win) return;
	st->win->fit = true;
	view_changed(st);
}

static bool pointer_busy(const struct ro_state *st) {
	return st->dragging || st->drawing || st->tb_dragging || st->slider_dragging ||
		   st->color_picker_dragging || st->moving_region ||
		   st->handle_dragging != HANDLE_NONE || region_anno_dragging(st) || textsel_dragging(&st->ts);
}

static enum ui_hit frame_hit(const struct ro_state *st) {
	if (!st->cursor_on || pointer_busy(st)) return UI_HIT_CONTENT;
	enum ui_hit hit = ui_frame_hit(&st->win->frame, st->ui_x, st->ui_y);
	return hit == UI_HIT_NONE ? UI_HIT_CONTENT : hit;
}

bool region_window_motion(struct ro_state *st) {
	struct ro_window *win = st->win;
	if (!win) return false;
	if (win->panning) {
		double z = win->zoom;
		win->pan_x -= (st->ui_x - win->pan_ux) / z;
		win->pan_y -= (st->ui_y - win->pan_uy) / z;
		win->pan_ux = st->ui_x;
		win->pan_uy = st->ui_y;
		view_changed(st);
		return true;
	}
	enum ui_hit hit = frame_hit(st);
	win->frame.hover = hit;
	if (hit == UI_HIT_CONTENT) return false;
	st->pressed_button = -1;
	region_set_hover(st, -1);
	return true;
}

static bool middle_pans(const struct ro_state *st, uint32_t button) {
	return button == BTN_MIDDLE && !region_button_action(&st->keys, KA_CANCEL, button) &&
		   !region_button_action(&st->keys, KA_CONFIRM, button);
}

bool region_window_button(struct ro_state *st, uint32_t serial, uint32_t time,
						  uint32_t button, uint32_t state) {
	struct ro_window *win = st->win;
	if (!win) return false;
	bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
	if (win->panning) {
		if (!pressed && button == win->pan_button) {
			win->panning = false;
			ginp_refresh_cursor(st);
		}
		return true;
	}
	enum ui_hit hit = frame_hit(st);
	if (!pressed) {
		if (button == BTN_LEFT && win->frame.close_armed) {
			win->frame.close_armed = false;
			if (hit == UI_HIT_CLOSE) ginp_request_cancel(st);
			region_render_request_redraw_all(st);
			return true;
		}
		return false;
	}
	if (hit != UI_HIT_CONTENT) {
		if (button != BTN_LEFT) return true;
		if (hit != UI_HIT_CLOSE) st->discard_armed = false;
		if (hit == UI_HIT_CLOSE) {
			win->frame.close_armed = true;
		} else if (hit == UI_HIT_TITLE) {
			if (win->title_click_ms && time - win->title_click_ms <= UI_DOUBLE_CLICK_MS) {
				win->title_click_ms = 0;
				if (win->frame.maximized)
					xdg_toplevel_unset_maximized(win->toplevel);
				else
					xdg_toplevel_set_maximized(win->toplevel);
			} else {
				win->title_click_ms = time;
				win->grabbed = true;
				xdg_toplevel_move(win->toplevel, st->wls->seat, serial);
			}
		} else {
			uint32_t edge = ui_hit_edge(hit);
			if (edge != XDG_TOPLEVEL_RESIZE_EDGE_NONE) {
				win->grabbed = true;
				xdg_toplevel_resize(win->toplevel, st->wls->seat, serial, edge);
			}
		}
		region_render_request_redraw_all(st);
		return true;
	}
	if (middle_pans(st, button) && !pointer_busy(st)) {
		win->panning = true;
		win->pan_button = button;
		win->pan_ux = st->ui_x;
		win->pan_uy = st->ui_y;
		ginp_refresh_cursor(st);
		return true;
	}
	return false;
}

int region_window_cursor(const struct ro_state *st) {
	const struct ro_window *win = st->win;
	if (!win) return -1;
	if (win->panning) return RCUR_MOVE;
	enum ui_hit hit = frame_hit(st);
	if (hit == UI_HIT_CONTENT) return -1;
	return ui_hit_edge(hit) != XDG_TOPLEVEL_RESIZE_EDGE_NONE ? RCUR_RESIZE0 + HANDLE[hit] : RCUR_DEFAULT;
}
