// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "region/wlr_state.h"
#include "ui/widgets.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void char_advances(cairo_t *cr, const char *s, size_t len, double k, double *xs) {
	for (size_t c = 0; c < len;) {
		size_t next = grabit_utf8_next(s, len, c);
		double x = cr ? ui_text_advance_n(cr, s, next) * k : k * next / len;
		for (size_t m = c + 1; m <= next; m++)
			xs[m] = x;
		c = next;
	}
}

int textsel_words_layout(struct ro_textsel *ts) {
	size_t total = 0;
	ts->cx_off = calloc(ts->words.n, sizeof *ts->cx_off);
	if (!ts->cx_off) return -1;
	for (size_t i = 0; i < ts->words.n; i++) {
		ts->cx_off[i] = total;
		total += strlen(ts->words.v[i].text) + 1;
	}
	ts->cx = calloc(total ? total : 1, sizeof *ts->cx);
	if (!ts->cx) return -1;
	cairo_t *cr = ui_measure_cr();
	ui_set_font(cr, TS_CARD_FONT, CAIRO_FONT_WEIGHT_NORMAL);
	for (size_t i = 0; i < ts->words.n; i++) {
		const char *t = ts->words.v[i].text;
		size_t len = strlen(t);
		double *xs = ts->cx + ts->cx_off[i];
		double full = ui_text_advance_n(cr, t, len), w = ts->boxes[i].w;
		char_advances(full > 0 ? cr : NULL, t, len, full > 0 ? w / full : w, xs);
	}
	return 0;
}

double textsel_char_x(const struct ro_textsel *ts, size_t w, size_t c) {
	return ts->cx[ts->cx_off[w] + c];
}

static int push_line(struct wrap *wr, size_t off, size_t len) {
	struct ro_textsel *ts = wr->ts;
	if (ts->card_n == wr->cap) {
		size_t nc = wr->cap ? wr->cap * 2 : 16;
		struct ro_card_line *v = realloc(ts->card_lines, nc * sizeof *v);
		if (!v) return -1;
		ts->card_lines = v;
		wr->cap = nc;
	}
	ts->card_lines[ts->card_n++] = (struct ro_card_line){off, len, NULL};
	return 0;
}

int textsel_wrap_para(struct wrap *wr, cairo_t *cr, size_t start, size_t end, double max) {
	const char *s = wr->ts->translation;
	if (start == end) return push_line(wr, start, 0);
	size_t line = start;
	while (line < end) {
		size_t brk = line, i = line;
		while (i < end) {
			size_t next = grabit_utf8_next(s, end, i);
			if (ui_text_advance_n(cr, s + line, next - line) > max) break;
			i = next;
			if (s[i - 1] == ' ') brk = i;
		}
		if (i >= end) return push_line(wr, line, end - line);
		size_t stop = brk > line ? brk : (i > line ? i : grabit_utf8_next(s, end, line));
		size_t len = stop - line;
		while (len > 0 && s[line + len - 1] == ' ')
			len--;
		if (push_line(wr, line, len) != 0) return -1;
		while (stop < end && s[stop] == ' ')
			stop++;
		line = stop;
	}
	return 0;
}

int textsel_index_lines(struct ro_textsel *ts, cairo_t *cr) {
	size_t total = 0;
	for (size_t i = 0; i < ts->card_n; i++)
		total += ts->card_lines[i].len + 1;
	ts->card_buf = malloc(total);
	ts->card_xs = malloc(total * sizeof *ts->card_xs);
	if (!ts->card_buf || !ts->card_xs) return -1;
	char *p = ts->card_buf;
	for (size_t i = 0; i < ts->card_n; i++) {
		struct ro_card_line *l = &ts->card_lines[i];
		memcpy(p, ts->translation + l->off, l->len);
		p[l->len] = '\0';
		l->text = p;
		double *xs = ts->card_xs + (p - ts->card_buf);
		xs[0] = 0;
		char_advances(cr, p, l->len, 1.0, xs);
		p += l->len + 1;
	}
	return 0;
}

void textsel_card_clear(struct ro_textsel *ts) {
	free(ts->card_lines);
	free(ts->card_buf);
	free(ts->card_xs);
	ts->card_lines = NULL;
	ts->card_buf = NULL;
	ts->card_xs = NULL;
	ts->card_n = 0;
}

size_t textsel_card_hit(const struct ro_state *st, int32_t ux, int32_t uy) {
	const struct ro_textsel *ts = &st->ts;
	struct rect card;
	if (!ts->card_n || !textsel_card_rect(st, &card)) return 0;
	double y = uy - (card.y + TS_CARD_HEAD) + ts->card_scroll;
	long li = (long)floor(y / TS_CARD_LINE);
	if (li < 0) return ts->card_lines[0].off;
	if ((size_t)li >= ts->card_n) li = (long)ts->card_n - 1;
	const struct ro_card_line *l = &ts->card_lines[li];
	if (y >= ts->card_n * TS_CARD_LINE) return l->off + l->len;
	const double *xs = textsel_line_xs(ts, l);
	double x = ux - (card.x + TS_PAD);
	size_t prev = 0;
	for (size_t i = 0; i < l->len;) {
		size_t next = grabit_utf8_next(l->text, l->len, i);
		if (x < (xs[prev] + xs[next]) / 2) return l->off + i;
		prev = next;
		i = next;
	}
	return l->off + l->len;
}

void textsel_card_clamp(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct rect card;
	if (!textsel_card_rect(st, &card)) return;
	double max = ts->card_n * TS_CARD_LINE - (card.h - TS_CARD_HEAD - TS_PAD);
	ts->card_scroll = fmax(fmin(ts->card_scroll, max), 0);
}
