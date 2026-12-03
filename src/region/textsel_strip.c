// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel.h"

#include "capture/save.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TS_STRIP_MAX_H 32000
#define TS_RECHECK_CONF 80.0f
#define TS_RECHECK_MAX 96
#define TS_RECHECK_LONG 8
#define TS_RECHECK_LONG_CONF 93.0f
#define TS_STRIP_SPAN 24

struct strip_slot {
	int32_t sx, sy, dx, dy, w, h;
	struct rect word;
};

static int border_luma(const unsigned char *d, int stride, const struct strip_slot *sl) {
	uint64_t sum = 0, n = 0;
	for (int y = sl->sy; y < sl->sy + sl->h; y++)
		for (int x = sl->sx; x < sl->sx + sl->w; x++) {
			if (y != sl->sy && y != sl->sy + sl->h - 1 && x != sl->sx && x != sl->sx + sl->w - 1) continue;
			sum += d[(size_t)y * stride + (size_t)x * 4];
			n++;
		}
	return n ? (int)(sum / n) : 255;
}

static bool slot_taken(const struct strip_slot *slots, size_t n, const struct grabit_ocr_word *x) {
	for (size_t k = 0; k < n; k++) {
		const struct strip_slot *sl = &slots[k];
		int32_t ox = i32min(x->x + x->w, sl->sx + sl->w) - i32max(x->x, sl->sx);
		int32_t oy = i32min(x->y + x->h, sl->sy + sl->h) - i32max(x->y, sl->sy);
		if (ox > 0 && oy > 0 && (int64_t)ox * oy * 2 >= (int64_t)x->w * x->h) return true;
	}
	return false;
}

static bool looks_joined(const struct grabit_ocr_word *x) {
	const char *t = x->text;
	for (size_t i = 0; t[i] && t[i + 1]; i++) {
		unsigned char a = (unsigned char)t[i], b = (unsigned char)t[i + 1];
		bool ad = a >= '0' && a <= '9', bd = b >= '0' && b <= '9';
		bool al = a >= 'a' && a <= 'z', bl = b >= 'a' && b <= 'z', bu = b >= 'A' && b <= 'Z';
		bool aa = al || (a >= 'A' && a <= 'Z');
		if ((aa && bd) || (ad && (bl || bu)) || (al && bu)) return true;
	}
	return grabit_utf8_count(t) >= TS_RECHECK_LONG && x->conf < TS_RECHECK_LONG_CONF;
}

static bool want_recheck(const struct grabit_ocr_word *x, bool joined) {
	if (x->h < 8 || x->w > x->h * 30) return false;
	return joined ? x->conf >= TS_RECHECK_CONF && looks_joined(x) : x->conf < TS_RECHECK_CONF;
}

struct strip_plan {
	struct strip_slot slots[TS_RECHECK_MAX];
	size_t n;
	int w, h;
};

static void plan_slot(struct strip_plan *p, const struct grabit_ocr_word *x, int iw, int ih, int32_t *y) {
	int32_t pad = x->h / 3 > 4 ? x->h / 3 : 4;
	int32_t x0 = i32max(x->x - pad, 0), y0 = i32max(x->y - pad, 0);
	int32_t x1 = i32min(x->x + x->w + pad, iw), y1 = i32min(x->y + x->h + pad, ih);
	struct rect wb = rect_intersect((struct rect){x->x, x->y, x->w, x->h}, (struct rect){x0, y0, x1 - x0, y1 - y0});
	int32_t gap = x->h;
	if (wb.w <= 0 || wb.h <= 0 || *y + gap * 2 + (y1 - y0) > TS_STRIP_MAX_H) return;
	*y += gap;
	p->slots[p->n++] = (struct strip_slot){x0, y0, gap, *y, x1 - x0, y1 - y0, {wb.x - x0, wb.y - y0, wb.w, wb.h}};
	*y += y1 - y0;
	p->w = i32max(p->w, x1 - x0 + 2 * gap);
	p->h = *y + gap;
}

static void plan_strip(struct strip_plan *p, const struct grabit_ocr_words *w, int iw, int ih) {
	int32_t y = 0;
	*p = (struct strip_plan){0};
	for (int q = 0; q < 2; q++)
		for (size_t i = 0; i < w->n && p->n < TS_RECHECK_MAX; i++) {
			const struct grabit_ocr_word *x = &w->v[i];
			if (want_recheck(x, q) && !slot_taken(p->slots, p->n, x)) plan_slot(p, x, iw, ih, &y);
		}
}

static void copy_slot(const unsigned char *src, int ss, unsigned char *d, int ds, const struct strip_slot *sl) {
	const struct rect wb = sl->word;
	bool inv = border_luma(src, ss, sl) < 128;
	int lo = 255, hi = 0;
	for (int y = wb.y; y < wb.y + wb.h; y++)
		for (int x = wb.x; x < wb.x + wb.w; x++) {
			int v = src[(size_t)(sl->sy + y) * ss + (size_t)(sl->sx + x) * 4];
			lo = v < lo ? v : lo;
			hi = v > hi ? v : hi;
		}
	int span = hi - lo < TS_STRIP_SPAN ? 255 : hi - lo;
	for (int y = wb.y; y < wb.y + wb.h; y++)
		for (int x = wb.x; x < wb.x + wb.w; x++) {
			int c = src[(size_t)(sl->sy + y) * ss + (size_t)(sl->sx + x) * 4];
			uint32_t v = (uint32_t)((inv ? hi - c : c - lo) * 255 / span);
			*(uint32_t *)(d + (size_t)(sl->dy + y) * ds + (size_t)(sl->dx + x) * 4) = 0xff000000u | v << 16 | v << 8 | v;
		}
}

static cairo_surface_t *build_strip(cairo_surface_t *gray, const struct strip_plan *p) {
	cairo_surface_t *dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, p->w, p->h);
	if (cairo_surface_status(dst) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(dst);
		return NULL;
	}
	cairo_surface_flush(gray);
	unsigned char *d = cairo_image_surface_get_data(dst);
	int ds = cairo_image_surface_get_stride(dst);
	memset(d, 0xff, (size_t)ds * p->h);
	for (size_t k = 0; k < p->n; k++)
		copy_slot(cairo_image_surface_get_data(gray), cairo_image_surface_get_stride(gray), d, ds, &p->slots[k]);
	cairo_surface_mark_dirty(dst);
	return dst;
}

static int strip_tsv(struct grabit_buf *b, const struct grabit_ocr_words *found, const struct strip_plan *p) {
	for (size_t i = 0; i < found->n; i++) {
		const struct grabit_ocr_word *x = &found->v[i];
		int32_t cy = x->y + x->h / 2;
		for (size_t k = 0; k < p->n; k++) {
			const struct strip_slot *sl = &p->slots[k];
			if (cy < sl->dy || cy >= sl->dy + sl->h || x->x < sl->dx || x->x + x->w > sl->dx + sl->w) continue;
			char line[96];
			snprintf(line, sizeof line, "5\t1\t%zu\t1\t1\t1\t%d\t%d\t%d\t%d\t%.2f\t", k + 1, sl->sx + x->x - sl->dx,
					 sl->sy + x->y - sl->dy, x->w, x->h, x->conf);
			if (grabit_buf_puts(b, line) != 0 || grabit_buf_puts(b, x->text) != 0 || grabit_buf_putc(b, '\n') != 0)
				return -1;
			break;
		}
	}
	return 0;
}

char *textsel_recheck(const char *bin, const char *lang, cairo_surface_t *gray, const struct grabit_ocr_words *seen,
					  const char *path) {
	struct strip_plan *p = malloc(sizeof *p);
	if (!p) return NULL;
	plan_strip(p, seen, cairo_image_surface_get_width(gray), cairo_image_surface_get_height(gray));
	cairo_surface_t *strip = p->n ? build_strip(gray, p) : NULL;
	char *tsv = NULL;
	if (strip && grabit_save_png_surface(strip, path, 1) == 0) tsv = grabit_ocr_run_tsv(bin, path, lang, 6, 0);
	if (strip) cairo_surface_destroy(strip);
	unlink(path);
	struct grabit_ocr_words found;
	struct grabit_buf b = {0};
	if (tsv && grabit_ocr_parse_tsv(tsv, &found) == 0) {
		if (strip_tsv(&b, &found, p) != 0 || grabit_buf_putc(&b, '\0') != 0) grabit_buf_free(&b);
		grabit_ocr_words_free(&found);
	}
	free(tsv);
	free(p);
	return b.data;
}
