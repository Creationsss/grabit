// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "ocr/words_internal.h"
#include "region/wlr_state.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TS_KEEP_FRAC 0.9
#define TS_CUT_TOL 1.5

struct span {
	double x0, y0, x1, y1;
};

static struct span word_span(struct rect a, double k, const struct grabit_ocr_word *w) {
	return (struct span){a.x + w->x / k, a.y + w->y / k, a.x + (w->x + w->w) / k, a.y + (w->y + w->h) / k};
}

static void place_word(struct grabit_ocr_word *w, struct span s, struct rect to, double k) {
	w->x = (int32_t)lround((s.x0 - to.x) * k);
	w->y = (int32_t)lround((s.y0 - to.y) * k);
	w->w = i32max(1, (int32_t)lround((s.x1 - to.x) * k) - w->x);
	w->h = i32max(1, (int32_t)lround((s.y1 - to.y) * k) - w->y);
}

void textsel_rebase_raw(struct ro_state *st, struct rect n) {
	struct ro_textsel *ts = &st->ts;
	struct grabit_ocr_words *raw = &ts->raw;
	double k = textsel_crop_ppl(st, n, 1.0), p = ts->ppl;
	size_t kept = 0;
	for (size_t i = 0; i < raw->n; i++) {
		struct grabit_ocr_word w = raw->v[i];
		struct span s = word_span(ts->area, p, &w);
		double iw = fmin(s.x1, n.x + n.w) - fmax(s.x0, n.x), ih = fmin(s.y1, n.y + n.h) - fmax(s.y0, n.y);
		if (iw <= 0 || ih <= 0 || iw * ih < (s.x1 - s.x0) * (s.y1 - s.y0) * TS_KEEP_FRAC) {
			free(w.text);
			continue;
		}
		place_word(&w, s, n, k);
		raw->v[kept++] = w;
	}
	raw->n = kept;
	ts->area = n;
	ts->ppl = k;
}

int textsel_dup_words(const struct grabit_ocr_words *src, struct grabit_ocr_words *dst) {
	*dst = (struct grabit_ocr_words){0};
	if (!src->n) return 0;
	dst->v = calloc(src->n, sizeof *dst->v);
	if (!dst->v) return -1;
	for (; dst->n < src->n; dst->n++) {
		dst->v[dst->n] = src->v[dst->n];
		dst->v[dst->n].text = strdup(src->v[dst->n].text);
		if (!dst->v[dst->n].text) {
			grabit_ocr_words_free(dst);
			return -1;
		}
	}
	return 0;
}

static bool center_in(const struct ro_textsel *ts, const struct grabit_ocr_word *w, struct rect r) {
	double cx = ts->area.x + (w->x + w->w / 2.0) / ts->ppl;
	double cy = ts->area.y + (w->y + w->h / 2.0) / ts->ppl;
	return cx >= r.x && cy >= r.y && cx < r.x + r.w && cy < r.y + r.h;
}

static void to_area(const struct ro_textsel *ts, struct grabit_ocr_word *w) {
	place_word(w, word_span(ts->scan_area, ts->scan_ppl, w), ts->area, ts->ppl);
}

static bool cut_by_scan(const struct ro_textsel *ts, const struct grabit_ocr_word *w) {
	struct rect sa = ts->scan_area, a = ts->area;
	double k = ts->ppl, tol = TS_CUT_TOL * k;
	double l = (sa.x - a.x) * k, t = (sa.y - a.y) * k, r = (sa.x + sa.w - a.x) * k, b = (sa.y + sa.h - a.y) * k;
	return (sa.x > a.x && w->x <= l + tol) || (sa.y > a.y && w->y <= t + tol) ||
		   (sa.x + sa.w < a.x + a.w && w->x + w->w >= r - tol) || (sa.y + sa.h < a.y + a.h && w->y + w->h >= b - tol);
}

static size_t insert_at(const struct grabit_ocr_word *v, size_t n, const struct grabit_ocr_word *f, size_t fallback) {
	size_t left = SIZE_MAX, right = SIZE_MAX;
	for (size_t i = 0; i < n; i++) {
		if (!grabit_ocr_beside(&v[i], f)) continue;
		if (v[i].x + v[i].w / 2 < f->x + f->w / 2) {
			if (left == SIZE_MAX || v[i].x > v[left].x) left = i;
		} else if (right == SIZE_MAX || v[i].x < v[right].x) {
			right = i;
		}
	}
	return left != SIZE_MAX ? left + 1 : right != SIZE_MAX ? right
														   : fallback;
}

int textsel_splice_part(struct ro_textsel *ts, struct grabit_ocr_words *found) {
	struct grabit_ocr_words *raw = &ts->raw;
	size_t kept = 0;
	for (size_t i = 0; i < found->n; i++) {
		to_area(ts, &found->v[i]);
		if (center_in(ts, &found->v[i], ts->core) && !cut_by_scan(ts, &found->v[i]))
			found->v[kept++] = found->v[i];
		else
			free(found->v[i].text);
	}
	found->n = kept;
	if (!kept) return 1;
	struct grabit_ocr_word *v = malloc((raw->n + kept) * sizeof *v);
	if (!v) {
		grabit_ocr_words_free(found);
		return -1;
	}
	size_t k = 0, at = SIZE_MAX;
	for (size_t i = 0; i < raw->n; i++) {
		if (!center_in(ts, &raw->v[i], ts->core)) {
			v[k++] = raw->v[i];
			continue;
		}
		if (at == SIZE_MAX) at = k;
		free(raw->v[i].text);
	}
	if (at == SIZE_MAX) {
		at = 0;
		double top = (ts->core.y - ts->area.y) * ts->ppl;
		while (at < k && v[at].y + v[at].h / 2.0 < top)
			at++;
	}
	for (size_t i = 0; i < kept; i++) {
		size_t pos = insert_at(v, k, &found->v[i], at);
		memmove(v + pos + 1, v + pos, (k - pos) * sizeof *v);
		v[pos] = found->v[i];
		k++;
		at = pos + 1;
	}
	free(raw->v);
	raw->v = v;
	raw->n = k;
	free(found->v);
	*found = (struct grabit_ocr_words){0};
	return 0;
}
