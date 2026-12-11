// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/window_internal.h"

#include "region/input/internal.h"
#include "region/region.h"
#include "region/render/internal.h"
#include "util/log.h"

#include <stdlib.h>

#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"

static void win_relayout(struct ro_state *st, int32_t w, int32_t h) {
	struct ro_window *win = st->win;
	win->go.logical_width = w;
	win->go.logical_height = h;
	win->go.width = w * grabit_output_scale(&win->go);
	win->go.height = h * grabit_output_scale(&win->go);
	win->frame.width = w;
	win->frame.height = h;
	st->ui_bounds = (struct rect){0, UI_TITLE_H, w, h - UI_TITLE_H};
	struct ro_output *o = region_window_out(st);
	if (!o) return;
	o->width = w;
	o->height = h;
}

static void xdg_surface_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
	struct ro_state *st = data;
	struct ro_window *win = st->win;
	if (st->cleanup) return;
	xdg_surface_ack_configure(xs, serial);
	int32_t w = win->frame.width, h = win->frame.height;
	if (!ui_window_pick_size(&win->frame, &w, &h)) {
		if (w < win->min_w) w = win->min_w;
		if (h < win->min_h) h = win->min_h;
		win->frame.float_w = w;
		win->frame.float_h = h;
	}
	win_relayout(st, w, h);
	struct ro_output *o = &st->outs[0];
	gren_output_configure(o);
	if (st->cursor_seen) region_window_cursor_from_ui(st);
	o->configured = true;
	gren_output_redraw(o);
}

static const struct xdg_surface_listener xdg_surface_listener_g = {
	.configure = xdg_surface_configure,
};

static void toplevel_configure(void *data, struct xdg_toplevel *tl, int32_t width,
							   int32_t height, struct wl_array *states) {
	(void)tl;
	struct ro_state *st = data;
	ui_window_configure_toplevel(&st->win->frame, width, height, states);
}

static void toplevel_close(void *data, struct xdg_toplevel *tl) {
	(void)tl;
	struct ro_state *st = data;
	if (st->cleanup) return;
	ginp_request_cancel(st);
	region_render_request_redraw_all(st);
}

static const struct xdg_toplevel_listener toplevel_listener_g = {
	.configure = toplevel_configure,
	.close = toplevel_close,
};

static void apply_scale(struct ro_state *st) {
	struct ro_window *win = st->win;
	int32_t scale = 0;
	for (size_t k = 0; k < win->n_entered; k++)
		for (size_t i = 0; i < st->wls->n_outputs; i++) {
			struct grabit_output *go = st->wls->outputs[i];
			if (go->wl_output != win->entered[k]) continue;
			int32_t s = grabit_output_scale(go);
			if (s > scale) scale = s;
		}
	if (scale <= 0 || scale == win->go.scale) return;
	win->go.scale = scale;
	struct ro_output *o = region_window_out(st);
	if (!o || !o->configured) return;
	win_relayout(st, o->width, o->height);
	gren_output_configure(o);
	if (st->cursor_seen) region_window_cursor_from_ui(st);
	region_render_request_redraw_all(st);
}

static void surface_enter(void *data, struct wl_surface *surface, struct wl_output *output) {
	(void)surface;
	struct ro_state *st = data;
	if (st->cleanup) return;
	struct ro_window *win = st->win;
	for (size_t k = 0; k < win->n_entered; k++)
		if (win->entered[k] == output) return;
	if (win->n_entered < RWIN_MAX_ENTERED) win->entered[win->n_entered++] = output;
	apply_scale(st);
}

static void surface_leave(void *data, struct wl_surface *surface, struct wl_output *output) {
	(void)surface;
	struct ro_state *st = data;
	if (st->cleanup) return;
	struct ro_window *win = st->win;
	for (size_t k = 0; k < win->n_entered; k++) {
		if (win->entered[k] != output) continue;
		win->entered[k] = win->entered[--win->n_entered];
		break;
	}
	apply_scale(st);
}

static const struct wl_surface_listener surface_listener_g = {
	.enter = surface_enter,
	.leave = surface_leave,
};

static void initial_size(const struct ro_state *st, const struct rect *area,
						 int32_t *out_w, int32_t *out_h, int32_t *min_w, int32_t *min_h) {
	int32_t tw, th;
	region_toolbar_size(st, &tw, &th);
	*min_w = tw + 2 * TB_GAP > UI_MIN_W ? tw + 2 * TB_GAP : UI_MIN_W;
	*min_h = UI_MIN_H;
	int32_t top = UI_TITLE_H + 2 * TB_GAP + th;
	int32_t want_w = area->w + 2 * RWIN_PAD;
	int32_t want_h = area->h + top + RWIN_PAD;
	int32_t max_w = 0, max_h = 0;
	for (size_t i = 0; i < st->wls->n_outputs; i++) {
		const struct grabit_output *o = st->wls->outputs[i];
		if (o->logical_width > max_w) max_w = o->logical_width;
		if (o->logical_height > max_h) max_h = o->logical_height;
	}
	if (max_w > 0 && want_w > max_w * 85 / 100) want_w = max_w * 85 / 100;
	if (max_h > 0 && want_h > max_h * 85 / 100) want_h = max_h * 85 / 100;
	*out_w = want_w < *min_w ? *min_w : want_w;
	*out_h = want_h < *min_h ? *min_h : want_h;
}

int region_window_create(struct ro_state *st, struct grabit_wl_state *s,
						 const struct region_window_req *req) {
	if (!s->wm_base) {
		log_error("edit: compositor lacks xdg_wm_base; cannot open the editor window");
		return -1;
	}
	struct ro_window *win = calloc(1, sizeof *win);
	if (!win) return -1;
	st->win = win;

	const struct grabit_output *prim = grabit_wl_primary_output(s);
	win->go.state = s;
	win->go.name = "window";
	win->go.scale = prim && prim->scale > 0 ? prim->scale : grabit_wl_max_scale(s);
	win->frame.title = req->title ? req->title : "grabit";
	win->frame.activated = true;
	win->zoom = 1.0;
	win->fit = true;
	win->pan_x = req->area.x + req->area.w / 2.0;
	win->pan_y = req->area.y + req->area.h / 2.0;

	int32_t w, h;
	initial_size(st, &req->area, &w, &h, &win->min_w, &win->min_h);
	win->frame.float_w = w;
	win->frame.float_h = h;
	win_relayout(st, w, h);

	struct ro_output *o = &st->outs[0];
	o->st = st;
	o->go = &win->go;
	o->idx = 0;
	o->area = req->area;
	o->surface = wl_compositor_create_surface(s->compositor);
	if (!o->surface) {
		log_error("edit: wl_compositor.create_surface failed");
		return -1;
	}
	wl_surface_add_listener(o->surface, &surface_listener_g, st);
	win->xdg_surface = xdg_wm_base_get_xdg_surface(s->wm_base, o->surface);
	xdg_surface_add_listener(win->xdg_surface, &xdg_surface_listener_g, st);
	win->toplevel = xdg_surface_get_toplevel(win->xdg_surface);
	xdg_toplevel_add_listener(win->toplevel, &toplevel_listener_g, st);
	xdg_toplevel_set_title(win->toplevel, win->frame.title);
	xdg_toplevel_set_app_id(win->toplevel, "grabit");
	xdg_toplevel_set_min_size(win->toplevel, win->min_w, win->min_h);
	wl_surface_commit(o->surface);
	return 0;
}

void region_window_destroy(struct ro_state *st) {
	struct ro_window *win = st->win;
	if (!win) return;
	if (win->toplevel) xdg_toplevel_destroy(win->toplevel);
	if (win->xdg_surface) xdg_surface_destroy(win->xdg_surface);
	free(win);
	st->win = NULL;
}

void region_window_draw_frame(cairo_t *cr, struct ro_output *o) {
	struct ro_window *win = o->st->win;
	cairo_save(cr);
	cairo_scale(cr, o->scale, o->scale);
	ui_frame_draw(&win->frame, cr);
	cairo_restore(cr);
}
