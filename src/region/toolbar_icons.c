// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/toolbar_internal.h"

#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/widgets.h"

#include <math.h>

#include <cairo/cairo.h>

#define ICON_HALF 0.36

static void toolbar_icon_pen(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.4);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	double half = s * ICON_HALF;
	cairo_move_to(cr, cx - half, cy + half * 0.3);
	cairo_curve_to(cr,
				   cx - half * 0.3, cy - half * 1.2,
				   cx + half * 0.3, cy + half * 1.2,
				   cx + half, cy - half * 0.3);
	cairo_stroke(cr);
}

static void icon_source(cairo_t *cr, double *r, double *g, double *b, double *a) {
	static const double TEXT[] = {GUI_C_TEXT};
	*r = TEXT[0];
	*g = TEXT[1];
	*b = TEXT[2];
	*a = 1.0;
	cairo_pattern_get_rgba(cairo_get_source(cr), r, g, b, a);
}

static void toolbar_icon_marker(cairo_t *cr, double cx, double cy, double s) {
	double half = s * ICON_HALF;
	double r, g, b, a;
	icon_source(cr, &r, &g, &b, &a);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	for (int i = 0; i < 2; i++) {
		cairo_set_source_rgba(cr, r, g, b, i ? a : a * 0.45);
		cairo_set_line_width(cr, i ? 2.4 * (s / 24.0) : s * 0.30);
		cairo_move_to(cr, cx - half, cy + half * 0.6);
		cairo_line_to(cr, cx + half, cy - half * 0.6);
		cairo_stroke(cr);
	}
}

static void toolbar_icon_line(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.4);
	double half = s * 0.38;
	cairo_move_to(cr, cx - half, cy + half);
	cairo_line_to(cr, cx + half, cy - half);
	cairo_stroke(cr);
}

static void toolbar_icon_rect(cairo_t *cr, double cx, double cy, double s) {
	cairo_set_line_width(cr, 2.4 * (s / 24.0));
	double half = s * ICON_HALF;
	cairo_rectangle(cr, cx - half, cy - half, half * 2, half * 2);
	cairo_stroke(cr);
}

static void toolbar_icon_ellipse(cairo_t *cr, double cx, double cy, double s) {
	cairo_set_line_width(cr, 2.4 * (s / 24.0));
	cairo_new_sub_path(cr);
	cairo_arc(cr, cx, cy, s * ICON_HALF, 0, 2.0 * M_PI);
	cairo_stroke(cr);
}

static void toolbar_icon_arrow(cairo_t *cr, double cx, double cy, double s) {
	double half = s * ICON_HALF;
	grabit_cairo_arrow(cr, cx - half, cy + half, cx + half, cy - half,
					   2.4 * (s / 24.0), 0.0);
}

static void toolbar_icon_arrow_pen(cairo_t *cr, double cx, double cy, double s) {
	double half = s * ICON_HALF;
	double w = 2.4 * (s / 24.0);
	double x1 = cx + half, y1 = cy - half;
	double c2x = cx + half * 0.15, c2y = cy + half * 0.55;
	cairo_set_line_width(cr, w);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to(cr, cx - half, cy + half);
	cairo_curve_to(cr, cx - half, cy - half * 0.45, c2x, c2y, x1, y1);
	cairo_stroke(cr);
	grabit_cairo_arrow_head(cr, c2x, c2y, x1, y1, w, 0.0);
}

static void toolbar_icon_pixelate(cairo_t *cr, double cx, double cy, double s) {
	double half = s * ICON_HALF;
	int n = 4;
	double cell = (half * 2) / n;
	for (int row = 0; row < n; row++) {
		for (int col = 0; col < n; col++) {
			double v = ((row * 7 + col * 3) % 5) / 5.0;
			cairo_set_source_rgba(cr, 0.5 + v * 0.4, 0.5 + v * 0.4, 0.5 + v * 0.4, 1);
			cairo_rectangle(cr, cx - half + col * cell, cy - half + row * cell, cell, cell);
			cairo_fill(cr);
		}
	}
}

static void toolbar_icon_spotlight(cairo_t *cr, double cx, double cy, double s) {
	double r, g, b, a;
	icon_source(cr, &r, &g, &b, &a);
	double hw = s * 0.42, hh = s * 0.34;
	double ix = s * 0.17, iy = s * 0.14;
	cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
	cairo_rectangle(cr, cx - hw, cy - hh, hw * 2, hh * 2);
	cairo_rectangle(cr, cx - ix, cy - iy, ix * 2, iy * 2);
	cairo_set_source_rgba(cr, r, g, b, a * 0.35);
	cairo_fill(cr);
	cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
	cairo_set_source_rgba(cr, r, g, b, a);
	cairo_set_line_width(cr, 2.2 * (s / 24.0));
	cairo_rectangle(cr, cx - ix, cy - iy, ix * 2, iy * 2);
	cairo_stroke(cr);
}

static void toolbar_icon_blur(cairo_t *cr, double cx, double cy, double s) {
	double r = s * 0.42;
	cairo_pattern_t *p = cairo_pattern_create_radial(cx, cy, 0, cx, cy, r);
	cairo_pattern_add_color_stop_rgba(p, 0.0, GUI_C_ICON_HI, 1.0);
	cairo_pattern_add_color_stop_rgba(p, 0.55, GUI_C_ICON_MID, 0.85);
	cairo_pattern_add_color_stop_rgba(p, 1.0, GUI_C_ICON_LO, 0.0);
	cairo_set_source(cr, p);
	cairo_new_sub_path(cr);
	cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
	cairo_fill(cr);
	cairo_pattern_destroy(p);
}

static void toolbar_icon_text(cairo_t *cr, double cx, double cy, double s) {
	ui_set_font(cr, s * 0.7, CAIRO_FONT_WEIGHT_BOLD);
	cairo_text_extents_t ext;
	cairo_text_extents(cr, "Aa", &ext);
	cairo_move_to(cr, cx - ext.width / 2.0 - ext.x_bearing,
				  cy + ext.height / 2.0);
	cairo_show_text(cr, "Aa");
}

static void toolbar_icon_counter(cairo_t *cr, double cx, double cy, double s) {
	double r = s * 0.42;
	cairo_set_line_width(cr, s * 0.12);
	cairo_new_sub_path(cr);
	cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
	cairo_stroke(cr);
	ui_set_font(cr, s * 0.6, CAIRO_FONT_WEIGHT_BOLD);
	cairo_text_extents_t ext;
	cairo_text_extents(cr, "1", &ext);
	cairo_move_to(cr, cx - ext.x_advance / 2.0,
				  cy - ext.height / 2.0 - ext.y_bearing);
	cairo_show_text(cr, "1");
}

static void toolbar_icon_callout(cairo_t *cr, double cx, double cy, double s) {
	double w = 2.2 * (s / 24.0);
	double hw = s * 0.38, hh = s * 0.25;
	double x0 = cx - hw, y0 = cy - hh - s * 0.10;
	double x1 = cx + hw, y1 = y0 + hh * 2;
	double r = s * 0.12;
	double tl = x0 + r + s * 0.04, tr = tl + s * 0.28;
	double tipx = tl + s * 0.07, tipy = y1 + s * 0.22;

	cairo_set_line_width(cr, w);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_new_path(cr);
	cairo_arc(cr, x1 - r, y0 + r, r, -M_PI / 2.0, 0.0);
	cairo_arc(cr, x1 - r, y1 - r, r, 0.0, M_PI / 2.0);
	cairo_line_to(cr, tr, y1);
	cairo_line_to(cr, tipx, tipy);
	cairo_line_to(cr, tl, y1);
	cairo_arc(cr, x0 + r, y1 - r, r, M_PI / 2.0, M_PI);
	cairo_arc(cr, x0 + r, y0 + r, r, M_PI, 3.0 * M_PI / 2.0);
	cairo_close_path(cr);
	cairo_stroke(cr);
}

static void toolbar_icon_eraser(cairo_t *cr, double cx, double cy, double s) {
	cairo_set_line_width(cr, 2.0 * (s / 24.0));
	cairo_save(cr);
	cairo_translate(cr, cx, cy);
	cairo_rotate(cr, -0.4);
	double hw = s * 0.42;
	double hh = s * 0.18;
	cairo_set_source_rgba(cr, GUI_C_ICON_MARKER, 1);
	cairo_rectangle(cr, -hw, -hh, hw * 2, hh * 2);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, GUI_C_ICON_METAL, 1);
	cairo_rectangle(cr, -hw, hh - hh * 0.4, hw * 2, hh * 0.4);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, GUI_C_SHADE, 1);
	cairo_rectangle(cr, -hw, -hh, hw * 2, hh * 2);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void toolbar_icon_line_style(cairo_t *cr, double cx, double cy, double s,
							 enum stroke_style style) {
	double half = s * 0.40;
	double lw = 2.6 * (s / 24.0);
	double d[2];
	int nd = grabit_stroke_dash(style, lw, d);
	cairo_set_line_width(cr, lw);
	cairo_set_line_cap(cr, nd > 0 ? CAIRO_LINE_CAP_ROUND : CAIRO_LINE_CAP_BUTT);
	cairo_set_dash(cr, d, nd, 0.0);
	cairo_move_to(cr, cx - half, cy);
	cairo_line_to(cr, cx + half, cy);
	cairo_stroke(cr);
	cairo_set_dash(cr, NULL, 0, 0.0);
}

static void toolbar_icon_rrect(cairo_t *cr, double cx, double cy, double s) {
	cairo_set_line_width(cr, 2.4 * (s / 24.0));
	double half = s * ICON_HALF;
	grabit_cairo_rounded_rect(cr, cx - half, cy - half, half * 2, half * 2,
							  half * 0.55);
	cairo_stroke(cr);
}

void toolbar_icon_for_tool(cairo_t *cr, enum tool_kind t,
						   double cx, double cy, double s) {
	static toolbar_icon_fn *const ICONS[TOOL_COUNT] = {
		[TOOL_PEN] = toolbar_icon_pen,
		[TOOL_MARKER] = toolbar_icon_marker,
		[TOOL_LINE] = toolbar_icon_line,
		[TOOL_RECT] = toolbar_icon_rect,
		[TOOL_RRECT] = toolbar_icon_rrect,
		[TOOL_ELLIPSE] = toolbar_icon_ellipse,
		[TOOL_ARROW] = toolbar_icon_arrow,
		[TOOL_ARROW_PEN] = toolbar_icon_arrow_pen,
		[TOOL_BLUR] = toolbar_icon_blur,
		[TOOL_PIXELATE] = toolbar_icon_pixelate,
		[TOOL_SPOTLIGHT] = toolbar_icon_spotlight,
		[TOOL_TEXT] = toolbar_icon_text,
		[TOOL_COUNTER] = toolbar_icon_counter,
		[TOOL_CALLOUT] = toolbar_icon_callout,
	};
	toolbar_icon_fn *fn = (unsigned)t < TOOL_COUNT ? ICONS[t] : NULL;
	(fn ? fn : toolbar_icon_eraser)(cr, cx, cy, s);
}
