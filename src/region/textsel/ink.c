// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel/internal.h"

#include "region/wlr_state.h"

#include <math.h>
#include <stdlib.h>

#define TS_INK_MIN 40
#define TS_INK_DIFF 90
#define TS_INK_MIXED 1u
#define TS_INK_LUMA 60
#define TS_INK_GRAY 40

static const struct ro_output *frozen_at(const struct ro_state *st, double x, double y) {
	for (size_t i = 0; i < st->n_outs; i++) {
		const struct ro_output *o = &st->outs[i];
		if (!o->cairo_frozen || o->area.w <= 0 || o->area.h <= 0) continue;
		cairo_format_t f = cairo_image_surface_get_format(o->cairo_frozen);
		if (f != CAIRO_FORMAT_ARGB32 && f != CAIRO_FORMAT_RGB24) continue;
		if (x >= o->area.x && y >= o->area.y && x < o->area.x + o->area.w && y < o->area.y + o->area.h)
			return o;
	}
	return NULL;
}

static int channel_median(const uint32_t *v, size_t n, int shift) {
	size_t hist[256] = {0}, acc = 0;
	for (size_t i = 0; i < n; i++)
		hist[(v[i] >> shift) & 0xff]++;
	for (int c = 0; c < 256; c++)
		if ((acc += hist[c]) * 2 >= n) return c;
	return 0;
}

static uint32_t median_px(const uint32_t *v, size_t n) {
	return (uint32_t)channel_median(v, n, 16) << 16 | (uint32_t)channel_median(v, n, 8) << 8 |
		   (uint32_t)channel_median(v, n, 0);
}

static int px_dist(uint32_t a, uint32_t b) {
	return abs((int)((a >> 16) & 0xff) - (int)((b >> 16) & 0xff)) +
		   abs((int)((a >> 8) & 0xff) - (int)((b >> 8) & 0xff)) + abs((int)(a & 0xff) - (int)(b & 0xff));
}

struct ink_box {
	const unsigned char *data;
	int stride;
	int x0, y0, x1, y1, m;
};

static bool ink_box(const struct ro_state *st, const struct grabit_ocr_word *w, struct ink_box *b) {
	const struct ro_textsel *ts = &st->ts;
	double lx = ts->area.x + (w->x + w->w / 2.0) / ts->ppl, ly = ts->area.y + (w->y + w->h / 2.0) / ts->ppl;
	const struct ro_output *o = frozen_at(st, lx, ly);
	if (!o) return false;
	cairo_surface_t *img = o->cairo_frozen;
	cairo_surface_flush(img);
	int iw = cairo_image_surface_get_width(img), ih = cairo_image_surface_get_height(img);
	double kx = (double)iw / o->area.w, ky = (double)ih / o->area.h;
	b->data = cairo_image_surface_get_data(img);
	b->stride = cairo_image_surface_get_stride(img);
	b->x0 = (int)floor((ts->area.x + w->x / ts->ppl - o->area.x) * kx);
	b->y0 = (int)floor((ts->area.y + w->y / ts->ppl - o->area.y) * ky);
	b->x1 = (int)ceil((ts->area.x + (w->x + w->w) / ts->ppl - o->area.x) * kx);
	b->y1 = (int)ceil((ts->area.y + (w->y + w->h) / ts->ppl - o->area.y) * ky);
	b->m = (int)ceil(kx * 2);
	return b->x0 - b->m >= 0 && b->y0 - b->m >= 0 && b->x1 + b->m <= iw && b->y1 + b->m <= ih &&
		   b->x1 > b->x0 && b->y1 > b->y0;
}

static uint32_t px_at(const struct ink_box *b, int x, int y) {
	return ((const uint32_t *)(b->data + (size_t)y * b->stride))[x];
}

static uint32_t ink_of(const struct ink_box *b, uint32_t *buf, uint32_t bg) {
	int maxd = 0;
	for (int y = b->y0; y < b->y1; y++)
		for (int x = b->x0; x < b->x1; x++) {
			int d = px_dist(px_at(b, x, y), bg);
			if (d > maxd) maxd = d;
		}
	size_t r = 0;
	for (int y = b->y0; maxd >= TS_INK_MIN && y < b->y1; y++)
		for (int x = b->x0; x < b->x1; x++)
			if (px_dist(px_at(b, x, y), bg) * 4 >= maxd * 3) buf[r++] = px_at(b, x, y);
	if (r == 0) return 0;
	uint32_t ink = 0xff000000u | median_px(buf, r);
	size_t near = 0;
	for (size_t i = 0; i < r; i++)
		near += px_dist(buf[i], ink) * 2 <= TS_INK_DIFF;
	return near * 3 < r * 2 ? TS_INK_MIXED : ink;
}

uint32_t textsel_word_ink(const struct ro_state *st, const struct grabit_ocr_word *w) {
	struct ink_box b;
	if (!ink_box(st, w, &b)) return 0;
	size_t n = (size_t)(b.x1 - b.x0 + 2 * b.m) * (size_t)(b.y1 - b.y0 + 2 * b.m);
	uint32_t *buf = malloc(n * sizeof *buf);
	if (!buf) return 0;
	size_t r = 0;
	for (int y = b.y0 - b.m; y < b.y1 + b.m; y++)
		for (int x = b.x0 - b.m; x < b.x1 + b.m; x++)
			buf[r++] = px_at(&b, x, y);
	uint32_t ink = ink_of(&b, buf, median_px(buf, r));
	free(buf);
	return ink;
}

static bool neutral(uint32_t c) {
	int r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
	int hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
	return hi - lo < TS_INK_GRAY;
}

bool textsel_ink_match(uint32_t a, uint32_t b) {
	if (!(a >> 24) || !(b >> 24) || px_dist(a, b) <= TS_INK_DIFF) return true;
	return abs((int)textsel_luma(a) - (int)textsel_luma(b)) <= TS_INK_LUMA && neutral(a) == neutral(b);
}
