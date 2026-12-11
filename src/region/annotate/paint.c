// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/annotate/annotate.h"

#include "ui/cairo_util.h"

#include "region/annotate/internal.h"
#include "region/region.h"
#include "ui/widgets.h"

#include <math.h>
#include <stdint.h>

#include <cairo/cairo.h>

static void ganno_set_color(cairo_t *cr, uint32_t color) {
	grabit_cairo_set_source_argb(cr, color, 1.0);
}

static void ganno_set_contrast_ink(cairo_t *cr, uint32_t color) {
	double lum = (0.299 * ((color >> 16) & 0xff) + 0.587 * ((color >> 8) & 0xff) +
				  0.114 * (color & 0xff)) /
				 255.0;
	double v = lum > 0.6 ? 0.0 : 1.0;
	cairo_set_source_rgba(cr, v, v, v, 1);
}

static void apply_stroke_style(cairo_t *cr, enum stroke_style style, double w) {
	double d[2];
	int n = grabit_stroke_dash(style, w, d);
	cairo_set_dash(cr, d, n, 0.0);
	if (n > 0) cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
}

static int32_t spot_strength(const struct annotation *a) {
	if (!a || !tool_is_layer(a->tool)) return 0;
	struct rect r = annotation_norm_rect(a);
	return (r.w >= 2 && r.h >= 2) ? annotation_width(a) : 0;
}

static void spot_hole(cairo_t *cr, const struct annotation *a) {
	if (!spot_strength(a)) return;
	struct rect r = annotation_norm_rect(a);
	cairo_rectangle(cr, r.x, r.y, r.w, r.h);
}

void ganno_paint_spotlights(cairo_t *cr, const struct annotation_list *list,
							const struct annotation *extra) {
	int32_t strongest = spot_strength(extra);
	size_t n = list ? list->n : 0;
	for (size_t i = 0; i < n; i++) {
		int32_t s = spot_strength(&list->items[i]);
		if (s > strongest) strongest = s;
	}
	if (!strongest) return;

	cairo_save(cr);
	cairo_push_group(cr);
	cairo_set_source_rgba(cr, 0, 0, 0, fmin(0.20 + strongest * 0.055, 0.9));
	cairo_paint(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	for (size_t i = 0; i < n; i++)
		spot_hole(cr, &list->items[i]);
	spot_hole(cr, extra);
	cairo_fill(cr);
	cairo_pop_group_to_source(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	cairo_paint(cr);
	cairo_restore(cr);
}

void annotation_paint_backdrop(cairo_t *cr, const struct annotation *a, double scale,
							   cairo_surface_t *backdrop) {
	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	double w = annotation_line_width(a) * scale;

	switch (a->tool) {
	case TOOL_RECT:
	case TOOL_RRECT:
	case TOOL_ELLIPSE:
	case TOOL_LINE: {
		struct rect nr = annotation_norm_rect(a);
		if (a->tool == TOOL_ELLIPSE && (nr.w < 2 || nr.h < 2)) break;
		ganno_set_color(cr, a->color);
		cairo_set_line_width(cr, w);
		if (a->tool == TOOL_LINE) cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		apply_stroke_style(cr, a->style, w);
		if (a->tool == TOOL_LINE) {
			cairo_move_to(cr, a->x0, a->y0);
			cairo_line_to(cr, a->x1, a->y1);
		} else if (a->tool == TOOL_RECT) {
			cairo_rectangle(cr, nr.x, nr.y, nr.w, nr.h);
		} else if (a->tool == TOOL_RRECT) {
			grabit_cairo_rounded_rect(cr, nr.x, nr.y, nr.w, nr.h, fmin(nr.w, nr.h) * 0.22);
		} else {
			cairo_save(cr);
			cairo_translate(cr, nr.x + nr.w / 2.0, nr.y + nr.h / 2.0);
			cairo_scale(cr, nr.w / 2.0, nr.h / 2.0);
			cairo_new_sub_path(cr);
			cairo_arc(cr, 0, 0, 1, 0, 2.0 * M_PI);
			cairo_restore(cr);
		}
		cairo_stroke(cr);
		break;
	}
	case TOOL_ARROW:
		ganno_set_color(cr, a->color);
		grabit_cairo_arrow(cr, a->x0, a->y0, a->x1, a->y1, w, ANNO_ARROW_MIN_HEAD);
		break;
	case TOOL_PEN:
	case TOOL_MARKER:
	case TOOL_ARROW_PEN:
	case TOOL_ERASER: {
		if (a->n_points < 1) break;
		if (a->tool == TOOL_MARKER)
			grabit_cairo_set_source_argb(cr, a->color, 0.4);
		else if (a->tool == TOOL_ERASER)
			cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
		else
			ganno_set_color(cr, a->color);
		cairo_set_line_width(cr, w);
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
		if (a->tool == TOOL_PEN || a->tool == TOOL_MARKER) apply_stroke_style(cr, a->style, w);
		ganno_paint_points(cr, a, w);
		break;
	}
	case TOOL_BLUR:
	case TOOL_PIXELATE: {
		struct rect nr = annotation_norm_rect(a);
		if (nr.w < 2 || nr.h < 2) break;
		(a->tool == TOOL_BLUR ? ganno_paint_blur : ganno_paint_pixelate)(cr, nr.x, nr.y, nr.w, nr.h, scale,
																		 annotation_width(a), backdrop);
		break;
	}
	case TOOL_TEXT: {
		if (!a->text || !a->text[0]) break;
		ui_set_font(cr, annotation_font_size(a) * scale, CAIRO_FONT_WEIGHT_BOLD);
		ganno_set_color(cr, a->color);
		cairo_move_to(cr, a->x0, a->y0);
		cairo_show_text(cr, a->text);
		break;
	}
	case TOOL_CALLOUT: {
		if (!a->text) break;
		double fs = annotation_font_size(a) * scale;
		ui_set_font(cr, fs, CAIRO_FONT_WEIGHT_BOLD);
		cairo_text_extents_t ext;
		cairo_text_extents(cr, a->text, &ext);
		if (!a->text[0]) {
			cairo_font_extents_t fe;
			cairo_font_extents(cr, &fe);
			ext.width = fs * 0.5;
			ext.height = fe.ascent;
			ext.y_bearing = -fe.ascent;
		}

		double pad = fs * 0.45;
		double bx = a->x0 - pad;
		double by = a->y0 + ext.y_bearing - pad;
		double bw = ext.width + pad * 2;
		double bh = ext.height + pad * 2;
		double bcx = bx + bw / 2.0, bcy = by + bh / 2.0;

		ganno_set_color(cr, a->color);
		double rad = fmin(bh * 0.32, fs * 0.5);
		double dx = a->x1 - bcx, dy = a->y1 - bcy;
		double hx = bw / 2.0, hy = bh / 2.0;
		if (fabs(dx) > hx || fabs(dy) > hy) {
			double tx = hx / fabs(dx), ty = hy / fabs(dy);
			bool vert = ty <= tx;
			double len = sqrt(dx * dx + dy * dy);
			double half = fmin(fs * 0.42, len * 0.32);
			double inset = fmin(rad, hx * 0.8);
			double b1x, b1y, b2x, b2y;
			if (vert) {
				double lo = bx + rad, hi = bx + bw - rad;
				half = fmin(half, fmax((hi - lo) / 2.0, 1.0));
				double c = fmin(fmax(bcx + dx * ty, lo + half), hi - half);
				double y = dy < 0 ? by + inset : by + bh - inset;
				b1x = c - half, b1y = y, b2x = c + half, b2y = y;
			} else {
				double lo = by + rad, hi = by + bh - rad;
				half = fmin(half, fmax((hi - lo) / 2.0, 1.0));
				double c = fmin(fmax(bcy + dy * tx, lo + half), hi - half);
				double x = dx < 0 ? bx + inset : bx + bw - inset;
				b1x = x, b1y = c - half, b2x = x, b2y = c + half;
			}
			cairo_move_to(cr, b1x, b1y);
			cairo_line_to(cr, a->x1, a->y1);
			cairo_line_to(cr, b2x, b2y);
			cairo_close_path(cr);
			cairo_fill(cr);
		}
		grabit_cairo_rounded_rect(cr, bx, by, bw, bh, rad);
		cairo_fill(cr);

		ganno_set_contrast_ink(cr, a->color);
		cairo_move_to(cr, a->x0, a->y0);
		cairo_show_text(cr, a->text);
		break;
	}
	case TOOL_COUNTER: {
		if (!a->text || !a->text[0]) break;
		double R = annotation_counter_radius(a) * scale;
		ganno_set_color(cr, a->color);
		cairo_new_sub_path(cr);
		cairo_arc(cr, a->x0, a->y0, R, 0, 2.0 * M_PI);
		cairo_fill(cr);

		ganno_set_contrast_ink(cr, a->color);
		double fs = R * 1.35;
		ui_set_font(cr, fs, CAIRO_FONT_WEIGHT_BOLD);
		cairo_text_extents_t ext;
		cairo_text_extents(cr, a->text, &ext);
		double maxw = R * 1.5;
		if (ext.width > maxw && ext.width > 0) {
			cairo_set_font_size(cr, fs * maxw / ext.width);
			cairo_text_extents(cr, a->text, &ext);
		}
		cairo_move_to(cr, a->x0 - ext.x_advance / 2.0,
					  a->y0 - ext.height / 2.0 - ext.y_bearing);
		cairo_show_text(cr, a->text);
		break;
	}
	case TOOL_SPOTLIGHT:
	case TOOL_COUNT:
		break;
	}
	cairo_restore(cr);
}

void annotation_paint(cairo_t *cr, const struct annotation *a, double scale) {
	annotation_paint_backdrop(cr, a, scale, NULL);
}

void annotation_list_paint(cairo_t *cr, const struct annotation_list *list,
						   int32_t origin_x, int32_t origin_y, double scale) {
	if (!list || list->n == 0) return;
	cairo_surface_t *target = cairo_get_target(cr);
	cairo_surface_t *overlay = NULL;
	if (cairo_surface_get_type(target) == CAIRO_SURFACE_TYPE_IMAGE)
		overlay = grabit_cairo_image_new(CAIRO_FORMAT_ARGB32,
										 cairo_image_surface_get_width(target),
										 cairo_image_surface_get_height(target));

	cairo_save(cr);
	cairo_translate(cr, -origin_x * scale, -origin_y * scale);
	cairo_scale(cr, scale, scale);
	if (!overlay) {
		cairo_push_group(cr);
		ganno_paint_spotlights(cr, list, NULL);
		for (size_t i = 0; i < list->n; i++)
			annotation_paint(cr, &list->items[i], 1.0);
		cairo_pop_group_to_source(cr);
		cairo_paint(cr);
		cairo_restore(cr);
		return;
	}
	cairo_restore(cr);

	cairo_t *oc = cairo_create(overlay);
	cairo_translate(oc, -origin_x * scale, -origin_y * scale);
	cairo_scale(oc, scale, scale);
	ganno_paint_spotlights(oc, list, NULL);
	for (size_t i = 0; i < list->n; i++)
		annotation_paint_backdrop(oc, &list->items[i], 1.0, target);
	cairo_destroy(oc);
	cairo_surface_flush(overlay);

	cairo_save(cr);
	cairo_identity_matrix(cr);
	cairo_set_source_surface(cr, overlay, 0, 0);
	cairo_paint(cr);
	cairo_restore(cr);
	cairo_surface_destroy(overlay);
}
