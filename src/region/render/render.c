// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "region/annotate/annotate.h"
#include "region/input/state.h"
#include "ui/cairo_util.h"
#include "ui/theme.h"
#include "util/util.h"
#include "wl/wl.h"

#include <stdint.h>
#include <string.h>

#include <cairo/cairo.h>
#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include "region/render/internal.h"
#include "region/window_internal.h"
#include "ui/colors.h"
#include "ui/widgets.h"

bool gren_fit_surface(cairo_surface_t **surf, int32_t pw, int32_t ph) {
	if (*surf && (cairo_image_surface_get_width(*surf) != pw ||
				  cairo_image_surface_get_height(*surf) != ph)) {
		cairo_surface_destroy(*surf);
		*surf = NULL;
	}
	if (*surf) return true;
	*surf = grabit_cairo_image_new(CAIRO_FORMAT_ARGB32, pw, ph);
	return false;
}

static uint64_t fnv_mix(uint64_t h, const struct annotation *a) {
	int32_t v[5] = {a->x0, a->y0, a->x1, a->y1, a->width};
	for (int k = 0; k < 5; k++)
		h = (h ^ (uint64_t)(uint32_t)v[k]) * 1099511628211ULL;
	return h;
}

static uint64_t spotlight_mix(uint64_t h, const struct annotation *a) {
	return a && tool_is_layer(a->tool) ? fnv_mix(h, a) : h;
}

static uint64_t spotlight_sig(const struct annotation_list *l,
							  const struct annotation *live) {
	uint64_t h = 1469598103934665603ULL;
	size_t n = l ? l->n : 0;
	for (size_t i = 0; i < n; i++)
		h = spotlight_mix(h, &l->items[i]);
	if (live && !tool_is_layer(live->tool)) return fnv_mix(h, live) ^ 0x9e3779b97f4a7c15ULL;
	return spotlight_mix(h, live);
}

void gren_anno_cache_ensure(struct ro_output *o, cairo_surface_t *dst,
							const struct annotation *live) {
	const struct annotation_list *annos = o->st->out_annos;
	int32_t S = o->scale;
	int32_t dragging = region_anno_dragging(o->st) ? 1 : 0;

	struct rect sel = {0};
	for (size_t i = 0; i < annos->n && !o->st->win; i++) {
		if (tool_samples_backdrop(annos->items[i].tool)) {
			sel = region_sel_rect(o->st);
			break;
		}
	}

	int32_t cw = o->pixel_width, ch = o->pixel_height;
	double rx = 0, ry = 0;
	if (o->st->win) {
		if (!o->cairo_frozen || o->area.w <= 0 || o->area.h <= 0) return;
		cw = cairo_image_surface_get_width(o->cairo_frozen);
		ch = cairo_image_surface_get_height(o->cairo_frozen);
		rx = (double)cw / o->area.w;
		ry = (double)ch / o->area.h;
	}
	bool had = gren_fit_surface(&o->anno_cache, cw, ch);
	uint64_t spot = spotlight_sig(annos, live);
	if (!o->anno_cache || (had && o->anno_cache_gen == annos->gen && o->anno_cache_skip == dragging &&
						   o->anno_cache_spot == spot && memcmp(&o->anno_cache_sel, &sel, sizeof sel) == 0))
		return;
	cairo_t *cc = cairo_create(o->anno_cache);
	cairo_set_operator(cc, CAIRO_OPERATOR_CLEAR);
	cairo_paint(cc);
	cairo_set_operator(cc, CAIRO_OPERATOR_OVER);
	if (o->st->win) {
		cairo_scale(cc, rx, ry);
		cairo_translate(cc, -o->area.x, -o->area.y);
	} else {
		cairo_translate(cc, -o->go->x * S, -o->go->y * S);
		cairo_scale(cc, S, S);
	}
	ganno_paint_spotlights(cc, annos, live);
	for (size_t i = 0; i < annos->n; i++)
		if (!(dragging && annos->items[i].selected))
			annotation_paint_backdrop(cc, &annos->items[i], 1.0, dst);
	if (live && !tool_is_layer(live->tool)) annotation_paint_backdrop(cc, live, 1.0, dst);
	cairo_destroy(cc);
	cairo_surface_flush(o->anno_cache);
	o->anno_cache_gen = annos->gen;
	o->anno_cache_sel = sel;
	o->anno_cache_skip = dragging;
	o->anno_cache_spot = spot;
	o->anno_ver++;
}

void gren_anno_cache_paint(cairo_t *cr, const struct ro_output *o) {
	cairo_save(cr);
	if (o->st->win) {
		double rx = (double)cairo_image_surface_get_width(o->anno_cache) / o->area.w;
		double ry = (double)cairo_image_surface_get_height(o->anno_cache) / o->area.h;
		cairo_rectangle(cr, o->area.x, o->area.y, o->area.w, o->area.h);
		cairo_clip(cr);
		cairo_translate(cr, o->area.x, o->area.y);
		cairo_scale(cr, 1.0 / rx, 1.0 / ry);
		cairo_set_source_surface(cr, o->anno_cache, 0, 0);
		cairo_matrix_t m;
		cairo_get_matrix(cr, &m);
		cairo_pattern_set_filter(cairo_get_source(cr),
								 m.xx >= 1.0 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
	} else {
		cairo_translate(cr, o->go->x, o->go->y);
		cairo_scale(cr, 1.0 / o->scale, 1.0 / o->scale);
		cairo_set_source_surface(cr, o->anno_cache, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
	}
	cairo_paint(cr);
	cairo_restore(cr);
}

void gren_paint_annos(cairo_t *cr, const struct ro_output *o, const struct annotation *live) {
	bool anno_drag = region_anno_dragging(o->st);
	if (o->anno_cache && !live && !anno_drag) {
		gren_anno_cache_paint(cr, o);
		return;
	}
	const struct annotation_list *annos = o->st->out_annos;
	cairo_push_group(cr);
	if (o->anno_cache) {
		gren_anno_cache_paint(cr, o);
	} else {
		for (size_t i = 0; i < annos->n; i++)
			if (!(anno_drag && annos->items[i].selected))
				annotation_paint(cr, &annos->items[i], 1.0);
	}
	if (anno_drag)
		for (size_t i = 0; i < annos->n; i++)
			if (annos->items[i].selected) annotation_paint(cr, &annos->items[i], 1.0);
	if (live) annotation_paint(cr, live, 1.0);
	cairo_pop_group_to_source(cr);
	cairo_paint(cr);
}

void gren_render_bottom_hint(cairo_t *cr, const struct ro_output *o, const char *hint) {
	int32_t S = o->scale;
	cairo_text_extents_t hext;
	ui_set_font(cr, 12.0 * S, CAIRO_FONT_WEIGHT_NORMAL);
	cairo_text_extents(cr, hint, &hext);
	double pad = 8.0 * S;
	double ty = (double)o->pixel_height - 24.0 * S;
	if (region_editing(o->st)) {
		struct rect t;
		region_toolbar_rect(o->st, &t);
		if (grabit_output_overlaps(o->go, t)) {
			double tb_top = (double)(t.y - o->go->y) * S;
			double tb_bot = (double)(t.y + t.h - o->go->y) * S;
			double pill_top = ty - hext.height - pad;
			if (pill_top < tb_bot + 6.0 * S && ty + pad > tb_top - 6.0 * S)
				ty = tb_top - 6.0 * S - pad;
		}
	}
	grabit_ui_hint_pill(cr, S, hint, (double)o->pixel_width / 2.0, ty, (double)o->pixel_width);
}

void gren_paint_anno_selection(cairo_t *cr, const struct ro_state *st) {
	if (!st->out_annos) return;
	double u = 1.0 / region_view_zoom(st);
	double sel_dash[2] = {4.0 * u, 4.0 * u};
	cairo_set_source_rgba(cr, GUI_C_INK, 0.9);
	cairo_set_line_width(cr, 1.2 * u);
	cairo_set_dash(cr, sel_dash, 2, 0);
	for (size_t i = 0; i < st->out_annos->n; i++) {
		const struct annotation *sa = &st->out_annos->items[i];
		if (!sa->selected) continue;
		cairo_rectangle(cr, sa->bbox.x - 2 * u, sa->bbox.y - 2 * u,
						sa->bbox.w + 4 * u, sa->bbox.h + 4 * u);
		cairo_stroke(cr);
	}
	cairo_set_dash(cr, NULL, 0, 0);
	const struct annotation *a = region_single_selection(st);
	if (!a) return;
	int mask = annotation_corner_mask(a);
	double hr = grabit_ui_radius(GUI_R_GLYPH);
	for (int c = 0; c < 4; c++) {
		if (!(mask & (1 << c))) continue;
		double hx = annotation_corner_x(a, c);
		double hy = annotation_corner_y(a, c);
		grabit_cairo_rect_r(cr, hx - 4 * u, hy - 4 * u, 8 * u, 8 * u, hr * u);
		cairo_set_source_rgba(cr, GUI_C_INK, 0.95);
		cairo_fill_preserve(cr);
		cairo_set_source_rgba(cr, GUI_C_SHADE, 0.85);
		cairo_set_line_width(cr, 1.0 * u);
		cairo_stroke(cr);
	}
}

static void frame_done(void *data, struct wl_callback *cb, uint32_t time) {
	(void)time;
	struct ro_output *o = data;
	wl_callback_destroy(cb);
	o->frame_cb = NULL;
	if (o->st->cleanup) return;
	if (o->dirty) gren_output_redraw(o);
}

const struct wl_callback_listener gren_frame_listener_g = {
	.done = frame_done,
};

static void output_request_redraw(struct ro_output *o) {
	o->dirty = true;
	if (o->frame_cb) return;
	gren_output_redraw(o);
}

void region_render_request_redraw_rect(struct ro_state *st, struct rect r) {
	if (st->win) {
		region_render_request_redraw_all(st);
		return;
	}
	for (size_t i = 0; i < st->n_outs; i++)
		if (grabit_output_overlaps(st->outs[i].go, r))
			output_request_redraw(&st->outs[i]);
}

void region_render_request_redraw_all(struct ro_state *st) {
	for (size_t i = 0; i < st->n_outs; i++)
		output_request_redraw(&st->outs[i]);
}

struct ro_output *region_render_find_by_surface(struct ro_state *st, struct wl_surface *s) {
	for (size_t i = 0; i < st->n_outs; i++)
		if (st->outs[i].surface == s) return &st->outs[i];
	return NULL;
}

static void layer_surface_configure(void *data, struct zwlr_layer_surface_v1 *ls,
									uint32_t serial, uint32_t w, uint32_t h) {
	struct ro_output *o = data;
	if (o->st->cleanup) {
		zwlr_layer_surface_v1_ack_configure(ls, serial);
		return;
	}
	o->width = (int32_t)w;
	o->height = (int32_t)h;
	zwlr_layer_surface_v1_ack_configure(ls, serial);

	gren_output_configure(o);
	o->configured = true;
	gren_output_redraw(o);
}

static void layer_surface_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
	(void)ls;
	struct ro_output *o = data;
	o->st->cancelled = true;
	o->st->finished = true;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener_g = {
	.configure = layer_surface_configure,
	.closed = layer_surface_closed,
};

void region_render_attach_layer(struct ro_output *o) {
	zwlr_layer_surface_v1_add_listener(o->layer_surface,
									   &layer_surface_listener_g, o);
}
