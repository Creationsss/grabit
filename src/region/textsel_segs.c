// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "ocr/words_internal.h"
#include "region/textsel_segs_internal.h"
#include "region/wlr_state.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SEG_FREE(t, f) free(b->f);
#define SEG_ALLOC(t, f) ok = (b->f = calloc(n, sizeof(t))) && ok;

struct key_idx {
	int32_t key;
	size_t idx;
};

static int key_idx_cmp(const void *pa, const void *pb) {
	const struct key_idx *a = pa, *b = pb;
	if (a->key != b->key) return a->key < b->key ? -1 : 1;
	return a->idx < b->idx ? -1 : a->idx > b->idx;
}

static int size_cmp(const void *pa, const void *pb) {
	size_t a = *(const size_t *)pa, b = *(const size_t *)pb;
	return a < b ? -1 : a > b;
}

static bool sort_by_key(const struct rect *boxes, size_t *idx, size_t n, bool by_y) {
	struct key_idx *t = malloc((n ? n : 1) * sizeof *t);
	if (!t) return false;
	for (size_t i = 0; i < n; i++)
		t[i] = (struct key_idx){by_y ? boxes[i].y : boxes[i].x, i};
	qsort(t, n, sizeof *t, key_idx_cmp);
	for (size_t i = 0; i < n; i++)
		idx[i] = t[i].idx;
	free(t);
	return true;
}

static void seg_build_free(struct seg_build *b) {
	SEG_ARRAYS(SEG_FREE)
}

static bool phrase_rtl(const struct seg_build *b, size_t n, size_t g) {
	size_t prev = n, fwd = 0, back = 0;
	for (size_t k = 0; k < n; k++) {
		size_t w = b->by_x[k];
		if (b->rank[w] != g) continue;
		if (prev != n) {
			fwd += w > prev;
			back += w < prev;
		}
		prev = w;
	}
	return back > fwd;
}

static int reorder_words(struct ro_textsel *ts, struct seg_build *b, size_t ns) {
	size_t n = ts->words.n;
	struct grabit_ocr_word *v = malloc(n * sizeof *v);
	struct rect *boxes = malloc(n * sizeof *boxes);
	size_t *order = malloc(ns * sizeof *order);
	if (!v || !boxes || !order) {
		free(v);
		free(boxes);
		free(order);
		return -1;
	}
	for (size_t g = 0; g < ns; g++) {
		b->key[g] = n;
		order[g] = g;
	}
	for (size_t i = 0; i < n; i++)
		if (i < b->key[b->rank[i]]) b->key[b->rank[i]] = i;
	for (size_t i = 1; i < ns; i++) {
		size_t v0 = order[i], j = i;
		for (; j > 0 && b->key[order[j - 1]] > b->key[v0]; j--)
			order[j] = order[j - 1];
		order[j] = v0;
	}
	size_t at = 0;
	for (size_t g = 0; g < ns; g++) {
		bool first = true, rtl = phrase_rtl(b, n, order[g]);
		for (size_t q = 0; q < n; q++) {
			size_t w = b->by_x[rtl ? n - 1 - q : q];
			if (b->rank[w] != order[g]) continue;
			v[at] = ts->words.v[w];
			boxes[at] = ts->boxes[w];
			ts->seg_of[at] = (int32_t)g;
			ts->segs[g] = first ? boxes[at] : rect_union(ts->segs[g], boxes[at]);
			first = false;
			at++;
		}
	}
	free(ts->words.v);
	free(ts->boxes);
	free(order);
	ts->words.v = v;
	ts->boxes = boxes;
	ts->n_segs = ns;
	return 0;
}

static uint8_t thin_edges(const char *s) {
	size_t len = strlen(s);
	if (!len) return 0;
	uint8_t out = 0;
	if (strchr("'\"`([{", s[0])) out |= TS_THIN_START;
	if (strchr(".,:;'\"`)]}!", s[len - 1])) out |= TS_THIN_END;
	return out;
}

static int32_t row_unit(const struct seg_build *b, size_t n, size_t i) {
	struct rect a = b->geo[i];
	int64_t w = 0, c = 0;
	struct span sp = near_rows(b, n, a, 0);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		size_t j = b->by_y[q];
		struct rect o = b->geo[j];
		if (b->cps[j] < 2 || !rect_same_row(a, o) || i32max(a.h, o.h) * 2 > i32min(a.h, o.h) * 3) continue;
		w += o.w;
		c += (int64_t)b->cps[j];
	}
	if (!c) {
		w = a.w;
		c = b->cps[i] ? (int64_t)b->cps[i] : 1;
	}
	return (int32_t)((double)w * TS_EM_PER_CHAR / (double)c);
}

static bool row_mono(const struct seg_build *b, size_t n, size_t i) {
	struct rect a = b->geo[i];
	double sum = 0, sq = 0;
	int k = 0;
	struct span sp = near_rows(b, n, a, 0);
	size_t m = sp.hi - sp.lo;
	memcpy(b->near, b->by_y + sp.lo, m * sizeof *b->near);
	qsort(b->near, m, sizeof *b->near, size_cmp);
	for (size_t q = 0; q < m; q++) {
		size_t j = b->near[q];
		struct rect o = b->geo[j];
		if (b->cps[j] < 4 || !rect_same_row(a, o) || i32max(a.h, o.h) * 2 > i32min(a.h, o.h) * 3) continue;
		double cw = (double)o.w / (double)b->cps[j];
		sum += cw;
		sq += cw * cw;
		k++;
	}
	if (k < 2) return true;
	double mean = sum / k, var = sq / k - mean * mean;
	return var <= mean * mean * TS_MONO_CV * TS_MONO_CV;
}

static bool seg_build_alloc(struct seg_build *b, size_t n) {
	*b = (struct seg_build){0};
	bool ok = true;
	SEG_ARRAYS(SEG_ALLOC)
	return ok;
}

static int build_segments(struct ro_state *st, const struct rect *bars, size_t n_bars) {
	struct ro_textsel *ts = &st->ts;
	size_t n = ts->words.n;
	ts->segs = calloc(n, sizeof *ts->segs);
	ts->seg_of = calloc(n, sizeof *ts->seg_of);
	struct seg_build b;
	int rc = -1;
	if (seg_build_alloc(&b, n) && ts->segs && ts->seg_of) {
		b.bars = bars;
		b.n_bars = n_bars;
		b.slop = (int32_t)ceil(TS_COL_SLOP * ts->ppl);
		for (size_t i = 0; i < n; i++) {
			const char *t = ts->words.v[i].text;
			b.geo[i] = grabit_ocr_word_rect(&ts->words.v[i]);
			b.cps[i] = grabit_utf8_count(t);
			b.sym[i] = symbols_only(t);
			b.thin[i] = thin_edges(t);
			b.ink[i] = textsel_word_ink(st, &ts->words.v[i]);
		}
		for (size_t i = 0; i < n; i++)
			b.max_h = i32max(b.max_h, b.geo[i].h);
		if (!sort_by_key(b.geo, b.by_x, n, false) || !sort_by_key(b.geo, b.by_y, n, true)) {
			seg_build_free(&b);
			return -1;
		}
		for (size_t i = 0; i < n; i++) {
			b.unit[i] = row_unit(&b, n, i);
			b.mono[i] = row_mono(&b, n, i);
		}
		size_t np = textsel_group_rows(n, &b);
		rc = reorder_words(ts, &b, textsel_split_columns(n, &b, np));
	}
	seg_build_free(&b);
	return rc;
}

static bool separator(const struct grabit_ocr_words *w, const bool *bar, size_t i) {
	struct rect a = grabit_ocr_word_rect(&w->v[i]);
	int in_row = 0;
	for (size_t j = 0; j < w->n; j++) {
		if (!bar[j]) continue;
		struct rect o = grabit_ocr_word_rect(&w->v[j]);
		in_row += rect_same_row(a, o);
		int32_t dx = abs((o.x + o.w / 2) - (a.x + a.w / 2)), dy = v_dist(o, a);
		if (j != i && !rect_same_row(a, o) && dx * 2 <= a.h && dy >= 0 && dy <= a.h * TS_BAR_REACH)
			return true;
	}
	return in_row >= TS_BAR_ROW;
}

static bool inline_bar(const struct grabit_ocr_words *w, const bool *bar, size_t i) {
	struct rect a = grabit_ocr_word_rect(&w->v[i]);
	bool left = false, right = false;
	for (size_t j = 0; j < w->n; j++) {
		struct rect o = grabit_ocr_word_rect(&w->v[j]);
		if (bar[j] || symbols_only(w->v[j].text) || !rect_same_row(a, o)) continue;
		int32_t reach = i32max(a.h, o.h) * 3 / 2;
		left |= o.x + o.w <= a.x && a.x - (o.x + o.w) <= reach;
		right |= o.x >= a.x + a.w && o.x - (a.x + a.w) <= reach;
	}
	return left && right;
}

static struct rect *take_bars(struct grabit_ocr_words *w, size_t *n_out) {
	size_t sz = w->n ? w->n : 1;
	bool *bar = calloc(sz, sizeof *bar), *sep = calloc(sz, sizeof *sep);
	struct rect *r = calloc(sz, sizeof *r);
	if (!bar || !sep || !r) {
		free(r);
		r = NULL;
	}
	for (size_t i = 0; r && i < w->n; i++)
		bar[i] = grabit_ocr_is_bar(w->v[i].text);
	for (size_t i = 0; r && i < w->n; i++)
		sep[i] = bar[i] && separator(w, bar, i);
	size_t k = 0, nb = 0;
	for (size_t i = 0; r && i < w->n; i++) {
		if (sep[i] || (bar[i] && !inline_bar(w, bar, i))) {
			if (sep[i]) r[nb++] = grabit_ocr_word_rect(&w->v[i]);
			free(w->v[i].text);
		} else {
			w->v[k++] = w->v[i];
		}
	}
	if (r) w->n = k;
	free(bar);
	free(sep);
	*n_out = nb;
	return r;
}

static int place_boxes(struct ro_textsel *ts) {
	ts->boxes = calloc(ts->words.n, sizeof *ts->boxes);
	if (!ts->boxes) return -1;
	for (size_t i = 0; i < ts->words.n; i++) {
		const struct grabit_ocr_word *w = &ts->words.v[i];
		int32_t x0 = ts->area.x + (int32_t)floor(w->x / ts->ppl);
		int32_t y0 = ts->area.y + (int32_t)floor(w->y / ts->ppl);
		int32_t x1 = ts->area.x + (int32_t)ceil((w->x + w->w) / ts->ppl);
		int32_t y1 = ts->area.y + (int32_t)ceil((w->y + w->h) / ts->ppl);
		ts->boxes[i] = (struct rect){x0, y0, x1 - x0, y1 - y0};
	}
	return 0;
}

int textsel_segment(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	size_t n_bars = 0;
	struct rect *bars = take_bars(&ts->words, &n_bars);
	int rc = bars ? 0 : -1;
	if (rc == 0 && ts->words.n > 0) {
		rc = place_boxes(ts);
		if (rc == 0) rc = build_segments(st, bars, n_bars);
		if (rc == 0) rc = textsel_words_layout(ts);
	}
	free(bars);
	return rc;
}
