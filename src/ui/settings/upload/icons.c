// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "ui/cairo_util.h"
#include "ui/widgets.h"

#include <math.h>

static void doc_path(cairo_t *cr, double x, double y, double w, double h) {
	double f = w * 0.32;
	cairo_move_to(cr, x, y + 2);
	cairo_line_to(cr, x, y + h - 2);
	cairo_curve_to(cr, x, y + h, x, y + h, x + 2, y + h);
	cairo_line_to(cr, x + w - 2, y + h);
	cairo_curve_to(cr, x + w, y + h, x + w, y + h, x + w, y + h - 2);
	cairo_line_to(cr, x + w, y + f);
	cairo_line_to(cr, x + w - f, y);
	cairo_line_to(cr, x + 2, y);
	cairo_curve_to(cr, x, y, x, y, x, y + 2);
	cairo_move_to(cr, x + w - f, y);
	cairo_line_to(cr, x + w - f, y + f);
	cairo_line_to(cr, x + w, y + f);
}

void upq_files_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, s / 22);
	double w = s * 0.5, h = s * 0.66;
	doc_path(cr, cx - w / 2 + s * 0.08, cy - h / 2 - s * 0.06, w, h);
	cairo_stroke(cr);
	cairo_move_to(cr, cx - w / 2 - s * 0.08, cy - h / 2 + s * 0.12);
	cairo_line_to(cr, cx - w / 2 - s * 0.08, cy + h / 2 + s * 0.08);
	cairo_line_to(cr, cx + w / 2 - s * 0.14, cy + h / 2 + s * 0.08);
	cairo_stroke(cr);
}

static void arrow_up(cairo_t *cr, double cx, double cy, double s) {
	cairo_move_to(cr, cx, cy + s / 2);
	cairo_line_to(cr, cx, cy - s / 2);
	cairo_move_to(cr, cx - s * 0.38, cy - s * 0.12);
	cairo_line_to(cr, cx, cy - s / 2);
	cairo_line_to(cr, cx + s * 0.38, cy - s * 0.12);
}

void upq_upload_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, s / 22);
	arrow_up(cr, cx, cy - s * 0.12, s * 0.55);
	cairo_move_to(cr, cx - s * 0.4, cy + s * 0.12);
	cairo_line_to(cr, cx - s * 0.4, cy + s * 0.36);
	cairo_line_to(cr, cx + s * 0.4, cy + s * 0.36);
	cairo_line_to(cr, cx + s * 0.4, cy + s * 0.12);
	cairo_stroke(cr);
}

void upq_file_upload_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, s / 24);
	double w = s * 0.62, h = s * 0.8;
	doc_path(cr, cx - w / 2, cy - h / 2, w, h);
	arrow_up(cr, cx, cy + h * 0.12, h * 0.36);
	cairo_stroke(cr);
}

static void trash_icon(cairo_t *cr, double cx, double cy, double s) {
	cairo_rectangle(cr, cx - s * 0.36, cy - s * 0.3, s * 0.72, s * 0.1);
	cairo_fill(cr);
	cairo_rectangle(cr, cx - s * 0.12, cy - s * 0.42, s * 0.24, s * 0.1);
	cairo_fill(cr);
	cairo_move_to(cr, cx - s * 0.28, cy - s * 0.16);
	cairo_line_to(cr, cx + s * 0.28, cy - s * 0.16);
	cairo_line_to(cr, cx + s * 0.22, cy + s * 0.42);
	cairo_line_to(cr, cx - s * 0.22, cy + s * 0.42);
	cairo_close_path(cr);
	cairo_fill(cr);
}

static void gear_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, s / 12);
	for (int i = 0; i < 8; i++) {
		double a = i * M_PI / 4;
		cairo_move_to(cr, cx + cos(a) * s * 0.28, cy + sin(a) * s * 0.28);
		cairo_line_to(cr, cx + cos(a) * s * 0.44, cy + sin(a) * s * 0.44);
	}
	cairo_stroke(cr);
	cairo_arc(cr, cx, cy, s * 0.28, 0, 2 * M_PI);
	cairo_stroke(cr);
	cairo_arc(cr, cx, cy, s * 0.1, 0, 2 * M_PI);
	cairo_fill(cr);
}

static void copy_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, 1.5);
	grabit_cairo_rect_r(cr, cx - s * 0.2, cy - s * 0.2, s * 0.6, s * 0.6, 2);
	cairo_stroke(cr);
	cairo_move_to(cr, cx - s * 0.4, cy + s * 0.2);
	cairo_line_to(cr, cx - s * 0.4, cy - s * 0.4);
	cairo_line_to(cr, cx + s * 0.2, cy - s * 0.4);
	cairo_stroke(cr);
}

static void open_icon(cairo_t *cr, double cx, double cy, double s) {
	ui_round_stroke(cr, 1.5);
	cairo_move_to(cr, cx, cy - s * 0.4);
	cairo_line_to(cr, cx - s * 0.4, cy - s * 0.4);
	cairo_line_to(cr, cx - s * 0.4, cy + s * 0.4);
	cairo_line_to(cr, cx + s * 0.4, cy + s * 0.4);
	cairo_line_to(cr, cx + s * 0.4, cy);
	cairo_move_to(cr, cx - s * 0.05, cy + s * 0.05);
	cairo_line_to(cr, cx + s * 0.45, cy - s * 0.45);
	cairo_move_to(cr, cx + s * 0.12, cy - s * 0.45);
	cairo_line_to(cr, cx + s * 0.45, cy - s * 0.45);
	cairo_line_to(cr, cx + s * 0.45, cy - s * 0.12);
	cairo_stroke(cr);
}

void upq_glyph(cairo_t *cr, enum upq_glyph g, double cx, double cy) {
	if (g == UG_UPLOAD)
		upq_upload_icon(cr, cx, cy, 16);
	else if (g == UG_TRASH)
		trash_icon(cr, cx, cy, 15);
	else if (g == UG_GEAR)
		gear_icon(cr, cx, cy, 15);
	else if (g == UG_OPEN)
		open_icon(cr, cx, cy, 14);
	else if (g == UG_COPY)
		copy_icon(cr, cx + 1, cy + 1, 14);
	else if (g == UG_CLOSE)
		grabit_cairo_cross(cr, cx, cy, 5, 1.6);
}
