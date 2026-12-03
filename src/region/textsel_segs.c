// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel.h"

#include "region/wlr_state.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TS_SEG_GAP 1.1
#define TS_SEG_GAP_PROP 0.9
#define TS_MONO_CV 0.06
#define TS_SEG_GAP_H 0.8
#define TS_THIN_GAP 0.35
#define TS_THIN_START 1
#define TS_THIN_END 2
#define TS_EM_PER_CHAR 1.6
#define TS_COL_SLOP 3
#define TS_COL_HITS 3
#define TS_COL_REACH 3
#define TS_GUTTER_REACH 8
#define TS_BAR_REACH 2
#define TS_BAR_ROW 2
#define TS_INK_MIN 40
#define TS_INK_DIFF 90
#define TS_INK_MIXED 1u
#define TS_INK_LUMA 60
#define TS_INK_GRAY 40

struct seg_build {
	size_t *by_x;
	size_t *by_y;
	size_t *near;
	int32_t max_h;
	int32_t *pid;
	int32_t *last;
	bool *start;
	bool *end;
	size_t *key;
	int32_t *unit;
	size_t *rank;
	size_t *cps;
	bool *sym;
	uint8_t *thin;
	uint32_t *ink;
	bool *mono;
	struct rect *geo;
	const struct rect *bars;
	size_t n_bars;
	int32_t slop;
};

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

struct span {
	size_t lo, hi;
};

static size_t y_lower(const struct seg_build *b, size_t n, int32_t y) {
	size_t lo = 0, hi = n;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		if (b->geo[b->by_y[mid]].y < y)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

static struct span near_rows(const struct seg_build *b, size_t n, struct rect a, int32_t reach) {
	return (struct span){y_lower(b, n, a.y - b->max_h - reach), y_lower(b, n, a.y + a.h + reach + 1)};
}

static struct rect word_rect(const struct grabit_ocr_word *w) {
	return (struct rect){w->x, w->y, w->w, w->h};
}

static int32_t v_overlap(struct rect a, struct rect b) {
	return i32min(a.y + a.h, b.y + b.h) - i32max(a.y, b.y);
}

static bool same_row(struct rect a, struct rect b) {
	return v_overlap(a, b) >= i32min(a.h, b.h) / 2;
}

static int32_t v_dist(struct rect a, struct rect b) {
	return a.y >= b.y + b.h ? a.y - (b.y + b.h) : b.y - (a.y + a.h);
}

static bool symbols_only(const char *s) {
	for (; *s; s++)
		if ((unsigned char)*s >= 0x80 || (*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') ||
			(*s >= 'A' && *s <= 'Z'))
			return false;
	return true;
}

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

static uint32_t word_ink(const struct ro_state *st, const struct grabit_ocr_word *w) {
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

static bool ink_match(uint32_t a, uint32_t b) {
	if (!(a >> 24) || !(b >> 24) || px_dist(a, b) <= TS_INK_DIFF) return true;
	return abs((int)textsel_luma(a) - (int)textsel_luma(b)) <= TS_INK_LUMA && neutral(a) == neutral(b);
}

static bool barred(const struct seg_build *b, struct rect l, struct rect r) {
	for (size_t k = 0; k < b->n_bars; k++) {
		struct rect s = b->bars[k];
		int32_t cx = s.x + s.w / 2;
		if (same_row(s, r) && cx >= l.x + l.w / 2 && cx <= r.x + r.w / 2) return true;
	}
	return false;
}

static bool between(const struct seg_build *b, size_t n, size_t li, size_t bi) {
	struct rect l = b->geo[li], r = b->geo[bi];
	struct span sp = near_rows(b, n, r, 0);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		size_t k = b->by_y[q];
		struct rect o = b->geo[k];
		int32_t cx = o.x + o.w / 2;
		if (k != li && k != bi && cx > l.x + l.w && cx < r.x && same_row(o, r) && same_row(o, l)) return true;
	}
	return false;
}

static bool mark_within(struct rect m, struct rect o) {
	int32_t cy = m.y + m.h / 2;
	return m.h < o.h && cy >= o.y && cy <= o.y + o.h;
}

static int32_t pair_unit(const struct seg_build *b, size_t li, size_t bi, int32_t mh, int32_t xh) {
	int32_t lo = i32min(b->unit[li], b->unit[bi]), hi = i32max(b->unit[li], b->unit[bi]);
	return !b->sym[li] && !b->sym[bi] && xh * 4 > mh * 5 ? hi : lo;
}

static bool joinable(const struct seg_build *b, size_t li, size_t bi) {
	struct rect l = b->geo[li], r = b->geo[bi];
	int32_t mh = i32min(l.h, r.h), xh = i32max(l.h, r.h);
	int32_t gap = r.x - (l.x + l.w);
	bool mark = (b->sym[li] && mark_within(l, r)) || (b->sym[bi] && mark_within(r, l));
	int edges = ((b->thin[li] & TS_THIN_END) != 0) + ((b->thin[bi] & TS_THIN_START) != 0);
	double gap_k = b->mono[li] || b->mono[bi] ? TS_SEG_GAP : TS_SEG_GAP_PROP;
	double reach = pair_unit(b, li, bi, mh, xh) * (gap_k + edges * TS_THIN_GAP / TS_EM_PER_CHAR);
	return v_overlap(l, r) >= mh / 2 && (mark || xh * 2 <= mh * 5) && gap >= -mh / 2 &&
		   gap <= i32max((int32_t)reach, (int32_t)(mh * TS_SEG_GAP_H)) && !barred(b, l, r) &&
		   ink_match(b->ink[li], b->ink[bi]);
}

static bool left_content(const struct seg_build *b, size_t n, struct rect hit, int32_t from) {
	struct span sp = near_rows(b, n, hit, 0);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		struct rect o = b->geo[b->by_y[q]];
		int32_t end = o.x + o.w;
		if (end > from && end < hit.x && same_row(o, hit)) return true;
	}
	return false;
}

static bool column_gap(const struct seg_build *b, size_t n, struct rect p, struct rect c) {
	int32_t lo = p.x + p.w + 1, hi = c.x + b->slop;
	int hits = 0;
	struct span sp = near_rows(b, n, c, i32max(b->max_h, c.h) * TS_COL_REACH);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		size_t k = b->by_y[q];
		const struct rect o = b->geo[k];
		int32_t reach = i32max(o.h, c.h) * TS_COL_REACH, dy = v_dist(o, c);
		if (b->start[k] && dy >= 0 && dy <= reach && o.x >= lo && o.x <= hi && left_content(b, n, o, p.x))
			hits++;
	}
	return hits >= TS_COL_HITS;
}

static bool gutter_end(const struct seg_build *b, size_t n, struct rect p) {
	int32_t edge = p.x + p.w;
	int hits = 0;
	struct span sp = near_rows(b, n, p, i32max(b->max_h, p.h) * TS_GUTTER_REACH);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		size_t k = b->by_y[q];
		const struct rect o = b->geo[k];
		int32_t reach = i32max(o.h, p.h) * TS_GUTTER_REACH, dy = v_dist(o, p);
		if (b->end[k] && b->start[k] && dy >= 0 && dy <= reach && abs(o.x + o.w - edge) <= b->slop &&
			!same_row(o, p))
			hits++;
	}
	return hits >= TS_COL_HITS;
}

static void seg_build_free(struct seg_build *b) {
	free(b->by_x);
	free(b->by_y);
	free(b->near);
	free(b->pid);
	free(b->last);
	free(b->start);
	free(b->end);
	free(b->key);
	free(b->rank);
	free(b->unit);
	free(b->cps);
	free(b->sym);
	free(b->thin);
	free(b->ink);
	free(b->mono);
	free(b->geo);
}

static size_t group_rows(size_t n, struct seg_build *b) {
	size_t np = 0;
	for (size_t k = 0; k < n; k++) {
		size_t w = b->by_x[k];
		int32_t best = -1, best_gap = 0;
		for (size_t g = 0; g < np; g++) {
			struct rect l = b->geo[b->last[g]];
			int32_t gap = abs(b->geo[w].x - (l.x + l.w));
			if (joinable(b, (size_t)b->last[g], w) && (best < 0 || gap < best_gap) &&
				!between(b, n, (size_t)b->last[g], w)) {
				best = (int32_t)g;
				best_gap = gap;
			}
		}
		if (best < 0) {
			best = (int32_t)np++;
			b->start[w] = true;
		}
		b->pid[w] = best;
		b->last[best] = (int32_t)w;
	}
	return np;
}

static size_t split_columns(size_t n, struct seg_build *b, size_t np) {
	for (size_t g = 0; g < np; g++)
		b->end[b->last[g]] = true;
	for (size_t g = 0; g < np; g++)
		b->last[g] = -1;
	size_t out = 0;
	for (size_t k = 0; k < n; k++) {
		size_t w = b->by_x[k];
		int32_t g = b->pid[w], prev = b->last[g];
		bool split = prev >= 0 && (column_gap(b, n, b->geo[prev], b->geo[w]) ||
								   (b->start[prev] && gutter_end(b, n, b->geo[prev])));
		b->last[g] = (int32_t)w;
		b->rank[w] = prev < 0 || split ? out++ : b->rank[prev];
	}
	return out;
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
		if (b->cps[j] < 2 || !same_row(a, o) || i32max(a.h, o.h) * 2 > i32min(a.h, o.h) * 3) continue;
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
		if (b->cps[j] < 4 || !same_row(a, o) || i32max(a.h, o.h) * 2 > i32min(a.h, o.h) * 3) continue;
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
	*b = (struct seg_build){
		.by_x = calloc(n, sizeof *b->by_x),
		.by_y = calloc(n, sizeof *b->by_y),
		.near = calloc(n, sizeof *b->near),
		.pid = calloc(n, sizeof *b->pid),
		.last = calloc(n, sizeof *b->last),
		.start = calloc(n, sizeof *b->start),
		.end = calloc(n, sizeof *b->end),
		.key = calloc(n, sizeof *b->key),
		.rank = calloc(n, sizeof *b->rank),
		.unit = calloc(n, sizeof *b->unit),
		.cps = calloc(n, sizeof *b->cps),
		.sym = calloc(n, sizeof *b->sym),
		.thin = calloc(n, sizeof *b->thin),
		.ink = calloc(n, sizeof *b->ink),
		.mono = calloc(n, sizeof *b->mono),
		.geo = calloc(n, sizeof *b->geo),
	};
	return b->by_x && b->by_y && b->near && b->pid && b->last && b->start && b->end && b->key && b->rank && b->unit &&
		   b->cps && b->sym && b->thin && b->ink && b->mono && b->geo;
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
			b.geo[i] = word_rect(&ts->words.v[i]);
			b.cps[i] = grabit_utf8_count(t);
			b.sym[i] = symbols_only(t);
			b.thin[i] = thin_edges(t);
			b.ink[i] = word_ink(st, &ts->words.v[i]);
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
		size_t np = group_rows(n, &b);
		rc = reorder_words(ts, &b, split_columns(n, &b, np));
	}
	seg_build_free(&b);
	return rc;
}

static bool separator(const struct grabit_ocr_words *w, const bool *bar, size_t i) {
	struct rect a = word_rect(&w->v[i]);
	int in_row = 0;
	for (size_t j = 0; j < w->n; j++) {
		if (!bar[j]) continue;
		struct rect o = word_rect(&w->v[j]);
		in_row += same_row(a, o);
		int32_t dx = abs((o.x + o.w / 2) - (a.x + a.w / 2)), dy = v_dist(o, a);
		if (j != i && !same_row(a, o) && dx * 2 <= a.h && dy >= 0 && dy <= a.h * TS_BAR_REACH)
			return true;
	}
	return in_row >= TS_BAR_ROW;
}

static bool inline_bar(const struct grabit_ocr_words *w, const bool *bar, size_t i) {
	struct rect a = word_rect(&w->v[i]);
	bool left = false, right = false;
	for (size_t j = 0; j < w->n; j++) {
		struct rect o = word_rect(&w->v[j]);
		if (bar[j] || symbols_only(w->v[j].text) || !same_row(a, o)) continue;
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
			if (sep[i]) r[nb++] = word_rect(&w->v[i]);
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
