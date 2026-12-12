// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/annotate/annotate.h"

#include "ui/cairo_util.h"

#include "region/annotate/internal.h"
#include "region/region.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SMOOTH_WINDOW 3

static void polyline_path(cairo_t *cr, const int32_t *p, size_t n) {
	cairo_move_to(cr, p[0], p[1]);
	for (size_t i = 1; i < n; i++)
		cairo_line_to(cr, p[i * 2], p[i * 2 + 1]);
}

static void curve_push(cairo_t *cr, double *wx, double *wy, size_t *nw, double x, double y) {
	if (*nw < 4) {
		wx[*nw] = x;
		wy[*nw] = y;
		(*nw)++;
	} else {
		for (size_t j = 0; j < 3; j++) {
			wx[j] = wx[j + 1];
			wy[j] = wy[j + 1];
		}
		wx[3] = x;
		wy[3] = y;
	}
	if (*nw == 4)
		cairo_curve_to(cr, wx[1] + (wx[2] - wx[0]) / 6.0, wy[1] + (wy[2] - wy[0]) / 6.0,
					   wx[2] - (wx[3] - wx[1]) / 6.0, wy[2] - (wy[3] - wy[1]) / 6.0,
					   wx[2], wy[2]);
}

static double pen_head_dir(const struct annotation *a, double w, double tip_x,
						   double tip_y, double *bx, double *by) {
	size_t n = a->n_points;
	if (n < 2) return 0.0;
	size_t last = n - 1;
	if (a->smooth && n >= 4) {
		if (last < (size_t)SMOOTH_WINDOW) return 0.0;
		last -= (size_t)SMOOTH_WINDOW;
	}
	double want = grabit_cairo_arrow_head_len(w, ANNO_ARROW_MIN_HEAD);
	double blen = 0.0;
	for (size_t i = last + 1; i-- > 0;) {
		double dx = tip_x - a->points[i * 2], dy = tip_y - a->points[i * 2 + 1];
		double len = sqrt(dx * dx + dy * dy);
		if (len > blen) {
			*bx = a->points[i * 2];
			*by = a->points[i * 2 + 1];
			blen = len;
		}
		if (len >= want) break;
	}
	return blen;
}

static size_t pen_trim_at(const int32_t *p, size_t n, double tip_x, double tip_y,
						  double want, double *out_x, double *out_y) {
	for (size_t i = n - 1; i > 0; i--) {
		double ax = p[i * 2], ay = p[i * 2 + 1];
		double bx = p[(i - 1) * 2], by = p[(i - 1) * 2 + 1];
		double da = hypot(tip_x - ax, tip_y - ay);
		double db = hypot(tip_x - bx, tip_y - by);
		if (db < want) continue;
		double span = db - da;
		double t = span > 0.0 ? fmin(fmax((want - da) / span, 0.0), 1.0) : 0.0;
		*out_x = ax + (bx - ax) * t;
		*out_y = ay + (by - ay) * t;
		return i;
	}
	return 0;
}

static void stroke_path(cairo_t *cr, const int32_t *p, size_t n, bool smooth, double lw) {
	if (!smooth || n < 4) {
		polyline_path(cr, p, n);
		return;
	}

	double step = fmax(lw * 0.75, 2.0);

	size_t lo = 0;
	size_t hi = n - 1 < (size_t)SMOOTH_WINDOW ? n - 1 : (size_t)SMOOTH_WINDOW;
	double sx = 0, sy = 0;
	for (size_t j = lo; j <= hi; j++) {
		sx += p[j * 2];
		sy += p[j * 2 + 1];
	}

	double wx[4], wy[4];
	size_t nw = 0;
	double lastx = 0, lasty = 0;

	for (size_t i = 0; i < n; i++) {
		double cx = sx / (double)(hi - lo + 1);
		double cy = sy / (double)(hi - lo + 1);

		bool take = nw == 0 || i + 1 == n;
		if (!take) {
			double dx = cx - lastx, dy = cy - lasty;
			take = dx * dx + dy * dy >= step * step;
		}
		if (take) {
			if (nw == 0) {
				cairo_move_to(cr, cx, cy);
				curve_push(cr, wx, wy, &nw, cx, cy);
			}
			curve_push(cr, wx, wy, &nw, cx, cy);
			lastx = cx;
			lasty = cy;
		}

		if (i + 1 + (size_t)SMOOTH_WINDOW < n) {
			hi++;
			sx += p[hi * 2];
			sy += p[hi * 2 + 1];
		}
		if (i + 1 > (size_t)SMOOTH_WINDOW) {
			sx -= p[lo * 2];
			sy -= p[lo * 2 + 1];
			lo++;
		}
	}
	curve_push(cr, wx, wy, &nw, lastx, lasty);
}

void ganno_paint_points(cairo_t *cr, const struct annotation *a, double w) {
	const int32_t *pts = a->points;
	size_t n_pts = a->n_points;
	int32_t *trimmed = NULL;
	double hx = 0, hy = 0, hlen = 0;
	if (a->tool == TOOL_ARROW_PEN && n_pts >= 2) {
		double tipx = pts[(n_pts - 1) * 2], tipy = pts[(n_pts - 1) * 2 + 1];
		hlen = pen_head_dir(a, w, tipx, tipy, &hx, &hy);
		if (hlen >= 0.001) {
			double head_len = fmin(grabit_cairo_arrow_head_len(w, ANNO_ARROW_MIN_HEAD), hlen * 0.5);
			double cx, cy;
			size_t keep = pen_trim_at(pts, n_pts, tipx, tipy, head_len, &cx, &cy);
			if (keep >= 1) {
				trimmed = malloc((keep + 1) * 2 * sizeof *trimmed);
				if (trimmed) {
					memcpy(trimmed, pts, keep * 2 * sizeof *trimmed);
					trimmed[keep * 2] = (int32_t)lround(cx);
					trimmed[keep * 2 + 1] = (int32_t)lround(cy);
					pts = trimmed;
					n_pts = keep + 1;
				}
			}
		}
	}

	stroke_path(cr, pts, n_pts, a->smooth, w);
	if (n_pts == 1) {
		cairo_arc(cr, pts[0], pts[1], w / 2.0, 0, 2.0 * M_PI);
		cairo_fill(cr);
	} else {
		cairo_stroke(cr);
	}
	if (a->tool == TOOL_ARROW_PEN && hlen >= 0.001)
		grabit_cairo_arrow_head(cr, hx, hy, a->points[(a->n_points - 1) * 2],
								a->points[(a->n_points - 1) * 2 + 1], w,
								ANNO_ARROW_MIN_HEAD);
	free(trimmed);
}
