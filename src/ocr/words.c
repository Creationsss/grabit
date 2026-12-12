// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ocr/words_internal.h"

#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TSV_LEVEL,
	   TSV_PAGE,
	   TSV_BLOCK,
	   TSV_PAR,
	   TSV_LINE,
	   TSV_WORD,
	   TSV_LEFT,
	   TSV_TOP,
	   TSV_WIDTH,
	   TSV_HEIGHT,
	   TSV_CONF,
	   TSV_TEXT,
	   TSV_COLS };

#define WORD_COORD_MAX (1 << 24)

static bool letter_cp(uint32_t c) {
	if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
	if (c < 0xC0 || c == 0xD7 || c == 0xF7) return false;
	if (c >= 0x2000 && c <= 0x2BFF) return false;
	if (c >= 0x3000 && c <= 0x303F) return false;
	if ((c >= 0x0300 && c <= 0x036F) || (c >= 0xE000 && c <= 0xF8FF) || c == 0xFFFD) return false;
	if (c >= 0x1F000 && c <= 0x1FAFF) return false;
	return !(c >= 0xFE30 && c <= 0xFE4F) && !(c >= 0xFF00 && c <= 0xFF0F);
}

size_t grabit_ocr_alnum_count(const char *s) {
	size_t n = 0, len = strlen(s);
	for (size_t i = 0; i < len;) {
		uint32_t cp;
		i += grabit_utf8_decode(s, len, i, &cp);
		n += letter_cp(cp);
	}
	return n;
}

bool grabit_ocr_beside(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	int32_t xh = a->h > b->h ? a->h : b->h;
	return grabit_ocr_same_row(a, b) && grabit_ocr_h_gap(a, b) <= xh * 3 / 2;
}

static bool blank(const char *s, size_t n) {
	for (size_t i = 0; i < n; i++)
		if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') return false;
	return true;
}

int grabit_ocr_words_push(struct grabit_ocr_words *out, size_t *cap, const struct grabit_ocr_word *w) {
	if (out->n == *cap) {
		size_t nc = *cap ? *cap * 2 : 64;
		struct grabit_ocr_word *v = realloc(out->v, nc * sizeof *v);
		if (!v) return -1;
		out->v = v;
		*cap = nc;
	}
	out->v[out->n++] = *w;
	return 0;
}

static int32_t coord(const char *s) {
	long v = strtol(s, NULL, 10);
	return v < 0 ? 0 : (v > WORD_COORD_MAX ? WORD_COORD_MAX : (int32_t)v);
}

static bool frame_edge(const char *t, size_t len, bool lead) {
	char c = lead ? t[0] : t[len - 1];
	if (c == '|') return true;
	if (lead && c == '[') return !memchr(t, ']', len);
	if (!lead && c == ']') return !memchr(t, '[', len);
	return false;
}

static void trim_frame(struct grabit_ocr_word *w) {
	size_t len = strlen(w->text), cps = grabit_utf8_count(w->text);
	if (!grabit_ocr_alnum_count(w->text)) return;
	while (len > 1 && frame_edge(w->text, len, true)) {
		int32_t cut = w->w / (int32_t)cps;
		memmove(w->text, w->text + 1, len--);
		w->x += cut;
		w->w -= cut;
		cps--;
	}
	while (len > 1 && frame_edge(w->text, len, false)) {
		w->w -= w->w / (int32_t)cps;
		w->text[--len] = '\0';
		cps--;
	}
}

int grabit_ocr_word_tsv(struct grabit_buf *b, const struct grabit_ocr_word *w) {
	char head[160];
	snprintf(head, sizeof head, "5\t1\t%d\t%d\t%d\t1\t%d\t%d\t%d\t%d\t%.3f\t", w->block, w->par, w->line, w->x, w->y,
			 w->w, w->h, (double)w->conf);
	return grabit_buf_puts(b, head) | grabit_buf_puts(b, w->text) | grabit_buf_putc(b, '\n') ? -1 : 0;
}

int grabit_ocr_parse_tsv(const char *tsv, struct grabit_ocr_words *out) {
	*out = (struct grabit_ocr_words){0};
	if (!tsv) return 0;
	size_t cap = 0;
	const char *line = tsv;
	while (*line) {
		const char *nl = strchr(line, '\n');
		size_t len = nl ? (size_t)(nl - line) : strlen(line);
		const char *col[TSV_COLS];
		size_t clen[TSV_COLS];
		int nc = 0;
		const char *p = line, *end = line + len;
		while (nc < TSV_COLS) {
			const char *tab = nc < TSV_TEXT ? memchr(p, '\t', (size_t)(end - p)) : NULL;
			const char *stop = tab ? tab : end;
			col[nc] = p;
			clen[nc] = (size_t)(stop - p);
			nc++;
			if (!tab) break;
			p = tab + 1;
		}
		if (nc == TSV_COLS && clen[TSV_LEVEL] == 1 && col[TSV_LEVEL][0] == '5') {
			while (clen[TSV_TEXT] > 0 && col[TSV_TEXT][clen[TSV_TEXT] - 1] == '\r')
				clen[TSV_TEXT]--;
			if (!blank(col[TSV_TEXT], clen[TSV_TEXT])) {
				struct grabit_ocr_word w = {
					.x = coord(col[TSV_LEFT]),
					.y = coord(col[TSV_TOP]),
					.w = coord(col[TSV_WIDTH]),
					.h = coord(col[TSV_HEIGHT]),
					.block = (int)strtol(col[TSV_BLOCK], NULL, 10),
					.par = (int)strtol(col[TSV_PAR], NULL, 10),
					.line = (int)strtol(col[TSV_LINE], NULL, 10),
					.conf = strtof(col[TSV_CONF], NULL),
					.votes = 1,
					.text = strndup(col[TSV_TEXT], clen[TSV_TEXT]),
				};
				if (w.text) {
					grabit_utf8_repair(w.text);
					trim_frame(&w);
				}
				if (w.w <= 0 || w.h <= 0) {
					free(w.text);
				} else if (!w.text || grabit_ocr_words_push(out, &cap, &w) != 0) {
					free(w.text);
					grabit_ocr_words_free(out);
					return -1;
				}
			}
		}
		if (!nl) break;
		line = nl + 1;
	}
	return 0;
}

void grabit_ocr_words_free(struct grabit_ocr_words *w) {
	for (size_t i = 0; i < w->n; i++)
		free(w->v[i].text);
	free(w->v);
	*w = (struct grabit_ocr_words){0};
}

bool grabit_ocr_same_line(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	return a->block == b->block && a->par == b->par && a->line == b->line;
}

bool grabit_ocr_is_bar(const char *s) {
	if (!*s) return false;
	size_t len = strlen(s);
	for (size_t i = 0; i < len;) {
		size_t next = grabit_utf8_next(s, len, i);
		size_t k = next - i;
		bool bar = (k == 1 && s[i] == '|') || (k == 2 && !memcmp(s + i, "\xc2\xa6", 2)) ||
				   (k == 3 && (!memcmp(s + i, "\xe2\x94\x82", 3) || !memcmp(s + i, "\xe2\x94\x83", 3) ||
							   !memcmp(s + i, "\xe2\x95\x91", 3)));
		if (!bar) return false;
		i = next;
	}
	return true;
}
