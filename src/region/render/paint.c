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

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <cairo/cairo.h>

#include "region/render/internal.h"
#include "ui/colors.h"
#include "ui/widgets.h"

const struct grabit_output *gren_hint_output(const struct ro_state *st) {
	if (st->win) return st->outs[0].go;
	if (!st->cursor_seen) return grabit_wl_primary_output(st->wls);
	return grabit_wl_output_at(st->wls, st->cursor_x, st->cursor_y);
}

bool gren_build_preview(const struct ro_state *st, struct annotation *preview) {
	if (!st->drawing) return false;
	int32_t px1 = st->cursor_x, py1 = st->cursor_y;
	region_apply_shape_snap(st->current_tool, st->shift_held, st->draw_x0, st->draw_y0,
							&px1, &py1);
	*preview = (struct annotation){
		.tool = st->current_tool,
		.x0 = st->draw_x0,
		.y0 = st->draw_y0,
		.x1 = px1,
		.y1 = py1,
		.color = st->current_color,
		.width = st->current_width,
		.font_size = ANNO_DEFAULT_FONT,
		.style = st->current_style,
		.smooth = st->current_smooth,
		.points = st->pen_points,
		.n_points = st->pen_n,
	};
	return true;
}

void gren_paint_dim(cairo_t *cr, const struct ro_output *o, const struct dim_args *d) {
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	cairo_set_source_rgba(cr, GUI_C_SHADE, REGION_DIM_A);
	if (d->sel_visible) {
		double snap_r = (d->snap && o->st->snap_radius > 0 &&
						 !region_snap_is_fullscreen(o->st))
							? (double)o->st->snap_radius * d->S
							: 0.0;
		cairo_rectangle(cr, d->box.x, d->box.y, d->box.w, d->box.h);
		grabit_cairo_rect_r(cr, d->sel.x, d->sel.y, d->sel.w, d->sel.h, snap_r);
		cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
		cairo_fill(cr);
		cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
		if (d->snap && o->st->snap_cur_alpha < 0.999) {
			cairo_set_source_rgba(cr, GUI_C_SHADE,
								  REGION_DIM_A * (1.0 - o->st->snap_cur_alpha));
			grabit_cairo_rect_r(cr, d->sel.x, d->sel.y, d->sel.w, d->sel.h, snap_r);
			cairo_fill(cr);
		}
	} else {
		cairo_rectangle(cr, d->box.x, d->box.y, d->box.w, d->box.h);
		cairo_fill(cr);
	}
}

void gren_paint_typing(cairo_t *cr, const struct ro_state *st) {
	double font = st->current_font;
	struct annotation typing = {
		.tool = st->text_tool,
		.x0 = st->text_x,
		.y0 = st->text_y,
		.x1 = st->text_ax,
		.y1 = st->text_ay,
		.color = st->current_color,
		.font_size = (int32_t)font,
		.text = (char *)st->text_buf,
	};
	if (st->text_tool == TOOL_CALLOUT) {
		annotation_paint(cr, &typing, 1.0);
		return;
	}
	ui_set_font(cr, font, CAIRO_FONT_WEIGHT_BOLD);
	cairo_font_extents_t fe;
	cairo_font_extents(cr, &fe);
	cairo_text_extents_t typed_ext = {0};
	if (st->text_len > 0)
		cairo_text_extents(cr, st->text_buf, &typed_ext);
	cairo_text_extents_t caret_ext = {0};
	size_t caret = st->text_caret < st->text_len ? st->text_caret : st->text_len;
	if (caret > 0) {
		char head[sizeof st->text_buf];
		memcpy(head, st->text_buf, caret);
		head[caret] = '\0';
		cairo_text_extents(cr, head, &caret_ext);
	}
	double pad = 4.0;
	double tw = typed_ext.x_advance > 0 ? typed_ext.x_advance : font * 0.6;
	cairo_set_source_rgba(cr, GUI_C_SHADE, 0.55);
	grabit_cairo_rect_r(cr, (double)st->text_x - pad,
						(double)st->text_y - fe.ascent - pad,
						tw + 2 * pad, fe.ascent + fe.descent + 2 * pad,
						grabit_ui_radius(GUI_R_TIP));
	cairo_fill(cr);
	if (st->text_len > 0) annotation_paint(cr, &typing, 1.0);
	double cursor_x = (double)st->text_x + caret_ext.x_advance;
	cairo_set_source_rgba(cr, GUI_C_ALERT, 1.0);
	cairo_set_line_width(cr, 1.5);
	cairo_move_to(cr, cursor_x, (double)st->text_y - fe.ascent);
	cairo_line_to(cr, cursor_x, (double)st->text_y + fe.descent);
	cairo_stroke(cr);
}

static int32_t view_x(const struct ro_output *o, int32_t x) {
	return (int32_t)lround((x - o->vx) * o->vs);
}

static int32_t view_y(const struct ro_output *o, int32_t y) {
	return (int32_t)lround((y - o->vy) * o->vs);
}

struct rect gren_view_rect(const struct ro_output *o, struct rect r) {
	int32_t l = view_x(o, r.x), t = view_y(o, r.y);
	return (struct rect){l, t, view_x(o, r.x + r.w) - l, view_y(o, r.y + r.h) - t};
}

void gren_paint_handles(cairo_t *cr, const struct ro_output *o, int32_t S) {
	int32_t hx[8], hy[8];
	region_handle_points(o->st, hx, hy);
	double hr = 6.0 * S;
	for (int i = 0; i < 8; i++) {
		int32_t x = view_x(o, hx[i]), y = view_y(o, hy[i]);
		cairo_set_source_rgba(cr, GUI_C_INK, 0.95);
		cairo_arc(cr, x, y, hr, 0, 2.0 * M_PI);
		cairo_fill(cr);
		cairo_set_source_rgba(cr, GUI_C_SHADE, 0.85);
		cairo_set_line_width(cr, 1.5 * S);
		cairo_arc(cr, x, y, hr, 0, 2.0 * M_PI);
		cairo_stroke(cr);
	}
}
