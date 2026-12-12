// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/toolbar/internal.h"

#include "ui/cairo_util.h"
#include "ui/colors.h"

#include <math.h>

#include <cairo/cairo.h>

void toolbar_icon_region(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.4);
	double hw = s * 0.42;
	double hh = s * 0.34;
	double arm = s * 0.16;
	double corners[4][2] = {
		{cx - hw, cy - hh},
		{cx + hw, cy - hh},
		{cx + hw, cy + hh},
		{cx - hw, cy + hh},
	};
	for (int i = 0; i < 4; i++) {
		double sx = corners[i][0] > cx ? -1.0 : 1.0;
		double sy = corners[i][1] > cy ? -1.0 : 1.0;
		cairo_move_to(cr, corners[i][0] + sx * arm, corners[i][1]);
		cairo_line_to(cr, corners[i][0], corners[i][1]);
		cairo_line_to(cr, corners[i][0], corners[i][1] + sy * arm);
	}
	cairo_stroke(cr);
	double dot = s * 0.05;
	cairo_arc(cr, cx, cy, dot, 0, 2.0 * M_PI);
	cairo_fill(cr);
}

void toolbar_icon_select(cairo_t *cr, double cx, double cy, double s) {
	double k = s / 20.0;
	double x = cx - 4.5 * k;
	double y = cy - 7.5 * k;
	cairo_move_to(cr, x, y);
	cairo_line_to(cr, x, y + 13.0 * k);
	cairo_line_to(cr, x + 3.2 * k, y + 10.2 * k);
	cairo_line_to(cr, x + 5.4 * k, y + 15.0 * k);
	cairo_line_to(cr, x + 7.6 * k, y + 14.0 * k);
	cairo_line_to(cr, x + 5.4 * k, y + 9.4 * k);
	cairo_line_to(cr, x + 9.6 * k, y + 9.4 * k);
	cairo_close_path(cr);
	cairo_fill(cr);
}

static void corner_marks(cairo_t *cr, double cx, double cy, double h, double arm) {
	for (int i = 0; i < 4; i++) {
		double sx = (i & 1) ? 1.0 : -1.0;
		double sy = (i & 2) ? 1.0 : -1.0;
		cairo_move_to(cr, cx + sx * h, cy + sy * (h - arm));
		cairo_line_to(cr, cx + sx * h, cy + sy * h);
		cairo_line_to(cr, cx + sx * (h - arm), cy + sy * h);
	}
	cairo_stroke(cr);
}

static void turn_arrow(cairo_t *cr, double cx, double cy, double s, bool redo) {
	double w = 2.8 * (s / 24.0);
	cairo_set_line_width(cr, w);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
	double r = s * 0.30;
	double yc = cy + s * 0.05;
	if (redo)
		cairo_arc(cr, cx, yc, r, -M_PI, 0.0);
	else
		cairo_arc_negative(cr, cx, yc, r, 0.0, -M_PI);
	cairo_stroke(cr);
	double end_x = redo ? cx + r : cx - r;
	double end_y = yc;
	double head_len = s * 0.24;
	double wing_w = s * 0.16;
	cairo_move_to(cr, end_x, end_y + head_len);
	cairo_line_to(cr, end_x - wing_w, end_y);
	cairo_line_to(cr, end_x + wing_w, end_y);
	cairo_close_path(cr);
	cairo_fill(cr);
}

void toolbar_icon_undo(cairo_t *cr, double cx, double cy, double s) {
	turn_arrow(cr, cx, cy, s, false);
}

void toolbar_icon_redo(cairo_t *cr, double cx, double cy, double s) {
	turn_arrow(cr, cx, cy, s, true);
}

void toolbar_icon_save(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 3.2);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_move_to(cr, cx - s * 0.36, cy);
	cairo_line_to(cr, cx - s * 0.08, cy + s * 0.28);
	cairo_line_to(cr, cx + s * 0.40, cy - s * 0.30);
	cairo_stroke(cr);
}

void toolbar_icon_cancel(cairo_t *cr, double cx, double cy, double s) {
	grabit_cairo_cross(cr, cx, cy, s * 0.34, 3.0 * (s / 24.0));
}

void toolbar_icon_popout(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.4);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	double h = s * 0.34;
	double gap = s * 0.14;
	cairo_move_to(cr, cx - gap, cy - h);
	cairo_line_to(cr, cx - h, cy - h);
	cairo_line_to(cr, cx - h, cy + h);
	cairo_line_to(cr, cx + h, cy + h);
	cairo_line_to(cr, cx + h, cy + gap);
	cairo_stroke(cr);
	double t = s * 0.40;
	cairo_move_to(cr, cx, cy);
	cairo_line_to(cr, cx + t, cy - t);
	cairo_move_to(cr, cx + t * 0.35, cy - t);
	cairo_line_to(cr, cx + t, cy - t);
	cairo_line_to(cr, cx + t, cy - t * 0.35);
	cairo_stroke(cr);
}

void toolbar_icon_fit(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.4);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	double h = s * 0.36;
	corner_marks(cr, cx, cy, h, s * 0.16);
	cairo_rectangle(cr, cx - h * 0.45, cy - h * 0.45, h * 0.9, h * 0.9);
	cairo_fill(cr);
}

void toolbar_icon_color_picker(cairo_t *cr, double cx, double cy, double s) {
	double w = 2.0 * (s / 24.0);
	cairo_set_line_width(cr, w);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

	double r = s * 0.40;
	double inner = r * 0.45;

	cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
	cairo_stroke(cr);

	cairo_move_to(cr, cx, cy - r);
	cairo_line_to(cr, cx, cy - inner);
	cairo_move_to(cr, cx, cy + inner);
	cairo_line_to(cr, cx, cy + r);
	cairo_move_to(cr, cx - r, cy);
	cairo_line_to(cr, cx - inner, cy);
	cairo_move_to(cr, cx + inner, cy);
	cairo_line_to(cr, cx + r, cy);
	cairo_stroke(cr);

	cairo_arc(cr, cx, cy, w * 1.4, 0, 2.0 * M_PI);
	cairo_fill(cr);
}

void toolbar_color_swatch(cairo_t *cr, double cx, double cy, double s,
						  uint32_t color, bool active) {
	double r = s * 0.42;
	grabit_cairo_set_source_argb(cr, color, 1);
	cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
	cairo_fill(cr);
	if (active)
		cairo_set_source_rgba(cr, GUI_C_INK, 1.0);
	else
		cairo_set_source_rgba(cr, GUI_C_SHADE, 0.45);
	cairo_set_line_width(cr, (active ? 2.2 : 1.2) * (s / 24.0));
	cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
	cairo_stroke(cr);
}

void toolbar_color_current(cairo_t *cr, double cx, double cy, double s,
						   uint32_t color, bool active) {
	double half = s * 0.46;
	grabit_cairo_rounded_rect(cr, cx - half, cy - half, half * 2, half * 2, s * 0.10);
	grabit_cairo_set_source_argb(cr, color, 1);
	cairo_fill_preserve(cr);
	if (active)
		cairo_set_source_rgba(cr, GUI_C_ACCENT, 1);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, 0.85);
	cairo_set_line_width(cr, (active ? 2.4 : 1.8) * (s / 24.0));
	cairo_stroke(cr);
}

void toolbar_icon_text_select(cairo_t *cr, double cx, double cy, double s) {
	toolbar_icon_stroke(cr, s, 2.2);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	corner_marks(cr, cx, cy, s * 0.38, s * 0.12);
	double tw = s * 0.22, th = s * 0.22;
	cairo_move_to(cr, cx - tw, cy - th);
	cairo_line_to(cr, cx + tw, cy - th);
	cairo_move_to(cr, cx, cy - th);
	cairo_line_to(cr, cx, cy + th);
	cairo_stroke(cr);
}
