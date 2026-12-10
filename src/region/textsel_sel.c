// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "region/wlr_state.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void textsel_set_note(struct ro_textsel *ts, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(ts->note, sizeof ts->note, fmt, ap);
	va_end(ap);
}

void textsel_clear_note(struct ro_textsel *ts) {
	ts->note[0] = '\0';
}

size_t textsel_word_len(const struct ro_textsel *ts, int32_t w) {
	return strlen(ts->words.v[w].text);
}

static bool same_seg(const struct ro_textsel *ts, size_t a, size_t b) {
	return ts->seg_of[a] == ts->seg_of[b];
}

static char *span_text(const struct ro_textsel *ts, struct ts_pos lo, struct ts_pos hi) {
	struct grabit_buf b = {0};
	bool emitted = false;
	for (int32_t i = lo.w; i <= hi.w; i++) {
		const char *t = ts->words.v[i].text;
		size_t from = i == lo.w ? lo.c : 0, to = i == hi.w ? hi.c : strlen(t);
		if (to <= from) continue;
		if (emitted && grabit_buf_putc(&b, same_seg(ts, (size_t)i - 1, (size_t)i) ? ' ' : '\n') != 0)
			goto oom;
		if (grabit_buf_putn(&b, t + from, to - from) != 0) goto oom;
		emitted = true;
	}
	if (grabit_buf_putc(&b, '\0') != 0) goto oom;
	return b.data;
oom:
	grabit_buf_free(&b);
	return NULL;
}

struct ts_pos textsel_text_end(const struct ro_textsel *ts) {
	int32_t last = (int32_t)ts->words.n - 1;
	return (struct ts_pos){last, textsel_word_len(ts, last)};
}

char *textsel_sel_text(const struct ro_textsel *ts, bool all_if_none) {
	if (!ts->words.n) return NULL;
	if (textsel_has_sel(ts)) {
		struct ts_pos lo, hi;
		textsel_sel_order(ts, &lo, &hi);
		return span_text(ts, lo, hi);
	}
	return all_if_none ? span_text(ts, (struct ts_pos){0, 0}, textsel_text_end(ts)) : NULL;
}

void textsel_note_status(struct ro_textsel *ts) {
	char *t = textsel_sel_text(ts, false);
	if (t && t[0])
		textsel_set_note(ts, "%zu %s selected", grabit_utf8_count(t), grabit_utf8_count(t) == 1 ? "character" : "characters");
	else
		textsel_set_note(ts, "%zu %s found", ts->words.n, ts->words.n == 1 ? "word" : "words");
	free(t);
}

void textsel_set_sel(struct ro_textsel *ts, struct ts_pos a, struct ts_pos b) {
	if (textsel_pos_cmp(ts->sa, a) == 0 && textsel_pos_cmp(ts->sb, b) == 0) return;
	ts->sa = a;
	ts->sb = b;
	textsel_note_status(ts);
}

void textsel_clear_sel(struct ro_textsel *ts) {
	textsel_set_sel(ts, (struct ts_pos){-1, 0}, (struct ts_pos){-1, 0});
}

static void pos_point(const struct ro_textsel *ts, struct ts_pos p, bool end, int32_t *x, int32_t *y) {
	struct rect b = ts->boxes[p.w];
	const char *t = ts->words.v[p.w].text;
	size_t len = strlen(t), c = p.c, d = p.c;
	if (end && c > 0)
		c = grabit_utf8_prev(t, c);
	else if (!end && d < len)
		d = grabit_utf8_next(t, len, d);
	double mid = (textsel_char_x(ts, (size_t)p.w, c) + textsel_char_x(ts, (size_t)p.w, d)) / 2;
	*x = b.x + (int32_t)lround(mid);
	*y = b.y + b.h / 2;
}

static struct ts_pos char_pos(const struct ro_textsel *ts, int32_t w, int32_t x, bool end) {
	const char *t = ts->words.v[w].text;
	size_t len = strlen(t);
	double rel = x - ts->boxes[w].x;
	for (size_t c = 0; c < len;) {
		size_t d = grabit_utf8_next(t, len, c);
		if (rel < textsel_char_x(ts, (size_t)w, d) || d >= len) return (struct ts_pos){w, end ? d : c};
		c = d;
	}
	return (struct ts_pos){w, end ? len : 0};
}

void textsel_mark_sel(const struct ro_textsel *ts, struct ts_mark *m) {
	*m = (struct ts_mark){0};
	if (textsel_card_open(ts)) m->text = textsel_sel_text(ts, true);
	if (!textsel_has_sel(ts) || !ts->boxes) return;
	struct ts_pos lo, hi;
	textsel_sel_order(ts, &lo, &hi);
	m->on = true;
	m->box = ts->boxes[lo.w];
	for (int32_t i = lo.w + 1; i <= hi.w; i++)
		m->box = rect_union(m->box, ts->boxes[i]);
	pos_point(ts, lo, false, &m->ax, &m->ay);
	pos_point(ts, hi, true, &m->bx, &m->by);
}

static int32_t axis_gap(int32_t v, int32_t lo, int32_t len) {
	return v < lo ? lo - v : (v >= lo + len ? v - (lo + len - 1) : 0);
}

static struct ts_pos mark_pos(const struct ro_textsel *ts, const struct ts_mark *m, int32_t x, int32_t y, bool end) {
	int32_t hit = textsel_word_at(ts, x, y, false);
	if (hit >= 0) return char_pos(ts, hit, x, end);
	int32_t best = -1, best_d = 0;
	for (size_t i = 0; i < ts->words.n; i++) {
		struct rect b = ts->boxes[i];
		if (y < b.y || y >= b.y + b.h || !rects_overlap(b, m->box)) continue;
		int32_t d = axis_gap(x, b.x, b.w);
		if (best < 0 || d < best_d) {
			best = (int32_t)i;
			best_d = d;
		}
	}
	if (best >= 0) {
		struct rect b = ts->boxes[best];
		return char_pos(ts, best, i32max(b.x, i32min(x, b.x + b.w - 1)), end);
	}
	for (size_t k = 0; k < ts->words.n; k++) {
		size_t i = end ? ts->words.n - 1 - k : k;
		struct rect b = ts->boxes[i];
		int32_t cy = b.y + b.h / 2;
		if (!rects_overlap(b, m->box)) continue;
		if (end ? cy < y : cy > y) return (struct ts_pos){(int32_t)i, end ? textsel_word_len(ts, (int32_t)i) : 0};
	}
	return (struct ts_pos){-1, 0};
}

void textsel_restore_sel(struct ro_textsel *ts, struct ts_mark *m) {
	if (m->on && ts->words.n) {
		struct ts_pos a = mark_pos(ts, m, m->ax, m->ay, false), b = mark_pos(ts, m, m->bx, m->by, true);
		if (a.w >= 0 && b.w >= 0 && textsel_pos_cmp(a, b) != 0) {
			ts->sa = a;
			ts->sb = b;
		}
	}
	if (textsel_card_open(ts)) {
		char *t = textsel_sel_text(ts, true);
		bool same = t && m->text && strcmp(t, m->text) == 0;
		free(t);
		if (!same) textsel_close_card(ts);
	}
	free(m->text);
	m->text = NULL;
}

static int64_t gap2(struct rect r, int32_t x, int32_t y) {
	int64_t dx = axis_gap(x, r.x, r.w), dy = axis_gap(y, r.y, r.h);
	return dx * dx + dy * dy * 9;
}

int32_t textsel_word_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest) {
	if (!nearest && !rect_contains(rect_inflate(ts->area, 2), x, y)) return -1;
	int32_t best = -1;
	int64_t best_d = 0;
	for (size_t i = 0; i < ts->words.n; i++) {
		int64_t d = gap2(rect_inflate(ts->boxes[i], 2), x, y);
		if (d == 0) return (int32_t)i;
		if (nearest && (best < 0 || d < best_d)) {
			best = (int32_t)i;
			best_d = d;
		}
	}
	return best;
}

struct ts_pos textsel_pos_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest) {
	int32_t w = textsel_word_at(ts, x, y, nearest);
	if (w < 0) return (struct ts_pos){-1, 0};
	const char *t = ts->words.v[w].text;
	size_t len = strlen(t), best = 0;
	double rel = x - ts->boxes[w].x, best_d = -1;
	for (size_t c = 0; c <= len; c = c < len ? grabit_utf8_next(t, len, c) : len + 1) {
		double d = fabs(textsel_char_x(ts, (size_t)w, c) - rel);
		if (best_d < 0 || d < best_d) {
			best_d = d;
			best = c;
		}
	}
	return (struct ts_pos){w, best};
}
