// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_TEXTSEL_SEGS_INTERNAL_H
#define GRABIT_REGION_TEXTSEL_SEGS_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "util/rect.h"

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

#define SEG_ARRAYS(X) \
	X(size_t, by_x)   \
	X(size_t, by_y)   \
	X(size_t, near)   \
	X(int32_t, pid)   \
	X(int32_t, last)  \
	X(bool, start)    \
	X(bool, end)      \
	X(size_t, key)    \
	X(int32_t, unit)  \
	X(size_t, rank)   \
	X(size_t, cps)    \
	X(bool, sym)      \
	X(uint8_t, thin)  \
	X(uint32_t, ink)  \
	X(bool, mono)     \
	X(struct rect, geo)
#define SEG_FIELD(t, f) t *f;

struct seg_build {
	SEG_ARRAYS(SEG_FIELD)
	int32_t max_h;
	const struct rect *bars;
	size_t n_bars;
	int32_t slop;
};

struct span {
	size_t lo, hi;
};

static inline size_t y_lower(const struct seg_build *b, size_t n, int32_t y) {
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

static inline struct span near_rows(const struct seg_build *b, size_t n, struct rect a, int32_t reach) {
	return (struct span){y_lower(b, n, a.y - b->max_h - reach), y_lower(b, n, a.y + a.h + reach + 1)};
}

static inline int32_t v_dist(struct rect a, struct rect b) {
	return a.y >= b.y + b.h ? a.y - (b.y + b.h) : b.y - (a.y + a.h);
}

static inline bool symbols_only(const char *s) {
	for (; *s; s++)
		if ((unsigned char)*s >= 0x80 || (*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') ||
			(*s >= 'A' && *s <= 'Z'))
			return false;
	return true;
}

size_t textsel_group_rows(size_t n, struct seg_build *b);
size_t textsel_split_columns(size_t n, struct seg_build *b, size_t np);

#endif
