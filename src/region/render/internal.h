// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_RENDER_INTERNAL_H
#define GRABIT_REGION_RENDER_INTERNAL_H

#include <cairo/cairo.h>
#include <wayland-client.h>

#include "region/wlr_state.h"

extern const struct wl_callback_listener gren_frame_listener_g;
void gren_anno_cache_ensure(struct ro_output *o, cairo_surface_t *dst,
							const struct annotation *live);
void gren_anno_cache_paint(cairo_t *cr, const struct ro_output *o);
void gren_paint_annos(cairo_t *cr, const struct ro_output *o, const struct annotation *live);
void gren_output_redraw(struct ro_output *o);
bool gren_fit_surface(cairo_surface_t **surf, int32_t pw, int32_t ph);
void gren_paint_anno_selection(cairo_t *cr, const struct ro_state *st);
void gren_render_bottom_hint(cairo_t *cr, const struct ro_output *o, const char *hint);

void gren_output_configure(struct ro_output *o);
void gren_overlay_view(struct ro_output *o);

struct dim_args {
	struct rect box, sel;
	int32_t S;
	bool sel_visible;
	bool snap;
};

const struct grabit_output *gren_hint_output(const struct ro_state *st);
bool gren_build_preview(const struct ro_state *st, struct annotation *preview);
void gren_paint_dim(cairo_t *cr, const struct ro_output *o, const struct dim_args *d);
void gren_paint_typing(cairo_t *cr, const struct ro_state *st);
struct rect gren_view_rect(const struct ro_output *o, struct rect r);
void gren_paint_handles(cairo_t *cr, const struct ro_output *o, int32_t S);

#endif
