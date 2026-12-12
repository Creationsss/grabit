// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "region/annotate/internal.h"

#include "util/rect.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include <cairo/cairo.h>

static cairo_surface_t *ganno_snap_region(cairo_t *cr, cairo_surface_t *backdrop,
										  double x, double y, double w, double h, struct rect *out) {
	cairo_save(cr);
	cairo_rectangle(cr, x, y, w, h);
	cairo_clip(cr);
	cairo_surface_t *target = backdrop ? backdrop : cairo_get_target(cr);
	cairo_surface_flush(target);
	cairo_format_t fmt = cairo_image_surface_get_format(target);
	if (fmt != CAIRO_FORMAT_ARGB32 && fmt != CAIRO_FORMAT_RGB24) goto fail;

	cairo_surface_t *layer = cairo_get_group_target(cr);
	if (layer == target || cairo_surface_get_type(layer) != CAIRO_SURFACE_TYPE_IMAGE)
		layer = NULL;

	double bx0 = x, by0 = y, bx1 = x + w, by1 = y + h;
	cairo_user_to_device(cr, &bx0, &by0);
	cairo_user_to_device(cr, &bx1, &by1);
	struct rect s = rect_intersect(
		rect_from_corners((int32_t)floor(fmin(bx0, bx1)), (int32_t)floor(fmin(by0, by1)),
						  (int32_t)ceil(fmax(bx0, bx1)), (int32_t)ceil(fmax(by0, by1))),
		(struct rect){0, 0, cairo_image_surface_get_width(target), cairo_image_surface_get_height(target)});
	if (s.w <= 0 || s.h <= 0) goto fail;

	cairo_surface_t *snap = cairo_image_surface_create(fmt, s.w, s.h);
	cairo_t *cr2 = cairo_create(snap);
	cairo_set_operator(cr2, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_surface(cr2, target, -s.x, -s.y);
	cairo_paint(cr2);
	if (layer) {
		cairo_surface_flush(layer);
		cairo_set_operator(cr2, CAIRO_OPERATOR_OVER);
		cairo_set_source_surface(cr2, layer, -s.x, -s.y);
		cairo_paint(cr2);
	}
	cairo_destroy(cr2);
	cairo_surface_flush(snap);
	if (!cairo_image_surface_get_data(snap)) {
		cairo_surface_destroy(snap);
		goto fail;
	}
	*out = s;
	return snap;
fail:
	cairo_restore(cr);
	return NULL;
}

void ganno_paint_pixelate(cairo_t *cr, double x, double y, double w, double h,
						  double scale, int32_t strength, cairo_surface_t *backdrop) {
	if (strength < 1) strength = 1;
	double cell = fmax(strength * 4.0 * scale, 6.0);
	struct rect s;
	cairo_surface_t *snap = ganno_snap_region(cr, backdrop, x, y, w, h, &s);
	if (!snap) return;
	const uint8_t *snap_data = cairo_image_surface_get_data(snap);
	int snap_stride = cairo_image_surface_get_stride(snap);

	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	for (double cy = y; cy < y + h; cy += cell) {
		for (double cx = x; cx < x + w; cx += cell) {
			double cw = fmin(cell, x + w - cx), ch = fmin(cell, y + h - cy);
			double dx0 = cx, dy0 = cy, dx1 = cx + cw, dy1 = cy + ch;
			cairo_user_to_device(cr, &dx0, &dy0);
			cairo_user_to_device(cr, &dx1, &dy1);
			struct rect p = rect_intersect(
				(struct rect){(int32_t)dx0, (int32_t)dy0, (int32_t)dx1 - (int32_t)dx0, (int32_t)dy1 - (int32_t)dy0}, s);
			if (p.w <= 0 || p.h <= 0) continue;

			uint64_t sr = 0, sg = 0, sb = 0;
			for (int32_t py = p.y; py < p.y + p.h; py++) {
				const uint32_t *row = (const uint32_t *)(snap_data + (size_t)(py - s.y) * snap_stride);
				for (int32_t px = p.x; px < p.x + p.w; px++) {
					uint32_t c = row[px - s.x];
					sr += (c >> 16) & 0xff;
					sg += (c >> 8) & 0xff;
					sb += c & 0xff;
				}
			}
			double n = (double)p.w * p.h;
			cairo_set_source_rgba(cr, sr / n / 255.0, sg / n / 255.0, sb / n / 255.0, 1.0);
			cairo_rectangle(cr, cx, cy, cw, ch);
			cairo_fill(cr);
		}
	}

	cairo_surface_destroy(snap);
	cairo_restore(cr);
}

static void blur_axis(const uint32_t *src, int src_rs, uint32_t *dst, int dst_rs,
					  int w, int h, int r, int horiz) {
	int len = horiz ? w : h;
	int lines = horiz ? h : w;
	if (len < 1) return;
	int src_line = horiz ? src_rs : 1;
	int dst_line = horiz ? dst_rs : 1;
	int src_step = horiz ? 1 : src_rs;
	int dst_step = horiz ? 1 : dst_rs;
	double norm = 1.0 / (2 * r + 1);
	for (int l = 0; l < lines; l++) {
		const uint32_t *sl = src + (size_t)l * src_line;
		uint32_t *dl = dst + (size_t)l * dst_line;
		long sr = 0, sg = 0, sb = 0;
		for (int k = -r; k <= r; k++) {
			int i = k < 0 ? 0 : (k >= len ? len - 1 : k);
			uint32_t p = sl[(size_t)i * src_step];
			sr += (p >> 16) & 0xff;
			sg += (p >> 8) & 0xff;
			sb += p & 0xff;
		}
		for (int i = 0; i < len; i++) {
			uint32_t r8 = (uint32_t)(sr * norm + 0.5);
			uint32_t g8 = (uint32_t)(sg * norm + 0.5);
			uint32_t b8 = (uint32_t)(sb * norm + 0.5);
			dl[(size_t)i * dst_step] = 0xff000000u | (r8 << 16) | (g8 << 8) | b8;
			int rem = i - r;
			if (rem < 0) rem = 0;
			int add = i + r + 1;
			if (add >= len) add = len - 1;
			uint32_t pr = sl[(size_t)rem * src_step];
			uint32_t pa = sl[(size_t)add * src_step];
			sr += (long)((pa >> 16) & 0xff) - (long)((pr >> 16) & 0xff);
			sg += (long)((pa >> 8) & 0xff) - (long)((pr >> 8) & 0xff);
			sb += (long)(pa & 0xff) - (long)(pr & 0xff);
		}
	}
}

static void ganno_box_blur(cairo_surface_t *s, int radius, int passes) {
	int w = cairo_image_surface_get_width(s);
	int h = cairo_image_surface_get_height(s);
	int stride = cairo_image_surface_get_stride(s);
	uint8_t *data = cairo_image_surface_get_data(s);
	if (!data || w < 1 || h < 1 || radius < 1) return;

	uint32_t *surf = (uint32_t *)data;
	int surf_rs = stride / 4;
	uint32_t *tmp = malloc((size_t)w * (size_t)h * sizeof *tmp);
	if (!tmp) return;
	for (int p = 0; p < passes; p++) {
		blur_axis(surf, surf_rs, tmp, w, w, h, radius, 1);
		blur_axis(tmp, w, surf, surf_rs, w, h, radius, 0);
	}
	free(tmp);
}

void ganno_paint_blur(cairo_t *cr, double x, double y, double w, double h,
					  double scale, int32_t strength, cairo_surface_t *backdrop) {
	struct rect s;
	cairo_surface_t *snap = ganno_snap_region(cr, backdrop, x, y, w, h, &s);
	if (!snap) return;

	if (strength < 1) strength = 1;
	int radius = (int)(strength * 2.5 * scale + 0.5);
	if (radius < 2) radius = 2;
	ganno_box_blur(snap, radius, 3);
	cairo_surface_mark_dirty(snap);

	cairo_identity_matrix(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_surface(cr, snap, s.x, s.y);
	cairo_paint(cr);

	cairo_surface_destroy(snap);
	cairo_restore(cr);
}
