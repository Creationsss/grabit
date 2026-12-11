// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel/internal.h"

#include "region/wlr_state.h"
#include "ui/cairo_util.h"

#include <math.h>
#include <stdio.h>
#include <unistd.h>

#define TS_MAX_SIDE 8000.0

double textsel_crop_ppl(const struct ro_state *st, struct rect area, double zoom) {
	double ppl = 1.0;
	for (size_t i = 0; i < st->n_outs; i++) {
		const struct ro_output *o = &st->outs[i];
		if (!o->cairo_frozen || o->area.w <= 0 || !rects_overlap(o->area, area)) continue;
		double k = (double)cairo_image_surface_get_width(o->cairo_frozen) / o->area.w;
		if (k > ppl) ppl = k;
	}
	if (ppl < 2.0) ppl = 2.0;
	ppl *= zoom;
	int32_t side = area.w > area.h ? area.w : area.h;
	if (side > 0 && side * ppl > TS_MAX_SIDE) ppl = TS_MAX_SIDE / side;
	return ppl;
}

cairo_surface_t *textsel_build_crop(const struct ro_state *st) {
	struct rect s = st->ts.scan_area;
	double k = st->ts.scan_ppl;
	int w = (int)ceil(s.w * k), h = (int)ceil(s.h * k);
	cairo_surface_t *dst = grabit_cairo_image_new(CAIRO_FORMAT_ARGB32, w, h);
	if (!dst) return NULL;
	cairo_t *cr = cairo_create(dst);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_paint(cr);
	cairo_scale(cr, k, k);
	cairo_translate(cr, -s.x, -s.y);
	for (size_t i = 0; i < st->n_outs; i++) {
		const struct ro_output *o = &st->outs[i];
		if (!o->cairo_frozen || o->area.w <= 0 || o->area.h <= 0 ||
			!rects_overlap(o->area, s))
			continue;
		int iw = cairo_image_surface_get_width(o->cairo_frozen);
		int ih = cairo_image_surface_get_height(o->cairo_frozen);
		if (iw <= 0 || ih <= 0) continue;
		cairo_save(cr);
		cairo_rectangle(cr, o->area.x, o->area.y, o->area.w, o->area.h);
		cairo_clip(cr);
		cairo_translate(cr, o->area.x, o->area.y);
		cairo_scale(cr, (double)o->area.w / iw, (double)o->area.h / ih);
		cairo_set_source_surface(cr, o->cairo_frozen, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
		cairo_paint(cr);
		cairo_restore(cr);
	}
	cairo_destroy(cr);
	cairo_surface_flush(dst);
	return dst;
}

void textsel_to_gray(cairo_surface_t *s) {
	cairo_surface_flush(s);
	unsigned char *d = cairo_image_surface_get_data(s);
	int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
	int stride = cairo_image_surface_get_stride(s);
	for (int y = 0; y < h; y++) {
		uint32_t *row = (uint32_t *)(d + (size_t)y * stride);
		for (int x = 0; x < w; x++) {
			uint32_t px = row[x];
			uint32_t g = textsel_luma(px);
			row[x] = (px & 0xff000000u) | (g << 16) | (g << 8) | g;
		}
	}
	cairo_surface_mark_dirty(s);
}

double textsel_mem_available(void) {
	FILE *f = fopen("/proc/meminfo", "r");
	if (f) {
		char line[128];
		unsigned long long kb = 0;
		while (fgets(line, sizeof line, f))
			if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) break;
		fclose(f);
		if (kb) return (double)kb * 1024.0;
	}
	long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);
	return pages > 0 && size > 0 ? (double)pages * (double)size : 0.0;
}
