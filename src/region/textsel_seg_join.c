// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "region/textsel_internal.h"
#include "region/textsel_segs_internal.h"

#include <stdlib.h>

static bool barred(const struct seg_build *b, struct rect l, struct rect r) {
	for (size_t k = 0; k < b->n_bars; k++) {
		struct rect s = b->bars[k];
		int32_t cx = s.x + s.w / 2;
		if (rect_same_row(s, r) && cx >= l.x + l.w / 2 && cx <= r.x + r.w / 2) return true;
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
		if (k != li && k != bi && cx > l.x + l.w && cx < r.x && rect_same_row(o, r) && rect_same_row(o, l)) return true;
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
	return rect_same_row(l, r) && (mark || xh * 2 <= mh * 5) && gap >= -mh / 2 &&
		   gap <= i32max((int32_t)reach, (int32_t)(mh * TS_SEG_GAP_H)) && !barred(b, l, r) &&
		   textsel_ink_match(b->ink[li], b->ink[bi]);
}

static bool left_content(const struct seg_build *b, size_t n, struct rect hit, int32_t from) {
	struct span sp = near_rows(b, n, hit, 0);
	for (size_t q = sp.lo; q < sp.hi; q++) {
		struct rect o = b->geo[b->by_y[q]];
		int32_t end = o.x + o.w;
		if (end > from && end < hit.x && rect_same_row(o, hit)) return true;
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
			!rect_same_row(o, p))
			hits++;
	}
	return hits >= TS_COL_HITS;
}

size_t textsel_group_rows(size_t n, struct seg_build *b) {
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

size_t textsel_split_columns(size_t n, struct seg_build *b, size_t np) {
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
