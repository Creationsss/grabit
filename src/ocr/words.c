// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ocr/words_internal.h"

#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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

static int push(struct grabit_ocr_words *out, size_t *cap, const struct grabit_ocr_word *w) {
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
				} else if (!w.text || push(out, &cap, &w) != 0) {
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

#define MERGE_MIN_CONF 50.0f
#define MERGE_NEW_LINE_CONF 75.0f
#define MERGE_REPLACE_MARGIN 15.0f
#define MERGE_FRAGMENT_SLACK 5.0f
#define MERGE_MAX_PARTS 4
#define MERGE_SPLIT_MAX 8

static int64_t area(const struct grabit_ocr_word *a) {
	return (int64_t)a->w * a->h;
}

static int64_t overlap_area(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	struct rect i = rect_intersect(grabit_ocr_word_rect(a), grabit_ocr_word_rect(b));
	return (int64_t)i.w * i.h;
}

static bool covers(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	int64_t m = area(a) < area(b) ? area(a) : area(b);
	return m > 0 && overlap_area(a, b) * 10 >= m;
}

static bool within(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b, int pct) {
	return area(a) > 0 && overlap_area(a, b) * 100 >= area(a) * pct;
}

static bool same_word(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	return covers(a, b) && strcasecmp(a->text, b->text) == 0;
}

static int insert_at(struct grabit_ocr_words *w, size_t *cap, size_t at,
					 const struct grabit_ocr_word *word) {
	if (push(w, cap, word) != 0) return -1;
	memmove(&w->v[at + 1], &w->v[at], (w->n - 1 - at) * sizeof *w->v);
	w->v[at] = *word;
	return 0;
}

static void drop_at(struct grabit_ocr_words *w, size_t i) {
	free(w->v[i].text);
	memmove(&w->v[i], &w->v[i + 1], (w->n - 1 - i) * sizeof *w->v);
	w->n--;
}

static size_t line_slot(const struct grabit_ocr_words *w, const struct grabit_ocr_word *e) {
	size_t first = w->n, after = 0;
	bool found = false;
	for (size_t i = 0; i < w->n; i++) {
		if (!grabit_ocr_same_line(&w->v[i], e)) continue;
		if (first == w->n) first = i;
		if (w->v[i].x < e->x) {
			after = i + 1;
			found = true;
		}
	}
	return found ? after : first;
}

static size_t reading_slot(const struct grabit_ocr_words *w, const struct grabit_ocr_word *e) {
	int32_t cy = e->y + e->h / 2;
	for (size_t i = 0; i < w->n; i++)
		if (w->v[i].y > cy) return i;
	return w->n;
}

static void take_word(struct grabit_ocr_word *b, struct grabit_ocr_word *e) {
	free(b->text);
	b->text = e->text;
	b->x = e->x;
	b->y = e->y;
	b->w = e->w;
	b->h = e->h;
	b->conf = e->conf;
	e->text = NULL;
}

static bool fragments(const struct grabit_ocr_words *base, const size_t *hit, int hits,
					  const struct grabit_ocr_word *e) {
	if (e->conf < MERGE_NEW_LINE_CONF) return false;
	char joined[256];
	size_t len = 0;
	for (int k = 0; k < hits; k++) {
		const struct grabit_ocr_word *b = &base->v[hit[k]];
		size_t bl = strlen(b->text);
		if (!within(b, e, 80) || e->conf + MERGE_FRAGMENT_SLACK < b->conf || len + bl >= sizeof joined)
			return false;
		if (k > 0) {
			const struct grabit_ocr_word *a = &base->v[hit[k - 1]];
			int32_t mh = a->h < b->h ? a->h : b->h;
			if ((b->x - (a->x + a->w)) * 4 >= mh) return false;
		}
		memcpy(joined + len, b->text, bl);
		len += bl;
	}
	joined[len] = '\0';
	if (hits > 1) return strcmp(joined, e->text) == 0;
	return grabit_ocr_alnum_count(e->text) > grabit_ocr_alnum_count(joined) &&
		   strstr(e->text, joined) != NULL;
}

static void sort_parts(const struct grabit_ocr_words *base, size_t *parts, int n, bool by_x) {
	for (int k = 1; k < n; k++)
		for (int j = k; j > 0; j--) {
			size_t a = parts[j - 1], b = parts[j];
			if (by_x ? base->v[a].x <= base->v[b].x : a >= b) break;
			parts[j] = a;
			parts[j - 1] = b;
		}
}

static bool join_fragments(struct grabit_ocr_words *base, size_t *parts, int hits,
						   struct grabit_ocr_word *e) {
	if (hits == 0 || hits > MERGE_MAX_PARTS || strchr(e->text, ' ')) return false;
	sort_parts(base, parts, hits, true);
	if (!fragments(base, parts, hits, e)) return false;
	take_word(&base->v[parts[0]], e);
	sort_parts(base, parts + 1, hits - 1, false);
	for (int k = 1; k < hits; k++)
		drop_at(base, parts[k]);
	return true;
}

static void replace_hit(struct grabit_ocr_word *b, struct grabit_ocr_word *e, int hits, float best,
						size_t an) {
	int32_t wmax = b->w > e->w ? b->w : e->w;
	bool loose = b->conf < MERGE_MIN_CONF;
	if (hits != 1 || e->conf < best + MERGE_REPLACE_MARGIN || (!an && grabit_ocr_alnum_count(b->text)) ||
		(!loose && abs(b->w - e->w) * 10 > wmax * 3))
		return;
	take_word(b, e);
}

static int place_word(struct grabit_ocr_words *base, size_t *cap, struct grabit_ocr_word *e, int new_block) {
	const struct grabit_ocr_word *near = NULL;
	for (size_t i = 0; i < base->n && !near; i++)
		if (grabit_ocr_beside(&base->v[i], e)) near = &base->v[i];
	if (!near && e->conf < MERGE_NEW_LINE_CONF) return 0;
	if (near) {
		e->block = near->block;
		e->par = near->par;
		e->line = near->line;
	} else {
		e->block += new_block;
	}
	size_t at = near ? line_slot(base, e) : reading_slot(base, e);
	if (insert_at(base, cap, at, e) != 0) return -1;
	e->text = NULL;
	return 0;
}

static int merge_one(struct grabit_ocr_words *base, size_t *cap, struct grabit_ocr_word *e,
					 int new_block) {
	for (size_t i = 0; i < base->n; i++)
		if (same_word(&base->v[i], e)) {
			if (e->conf > base->v[i].conf) base->v[i].conf = e->conf;
			return 0;
		}
	size_t hit = base->n, parts[MERGE_MAX_PARTS];
	int hits = 0;
	float best = -1;
	for (size_t i = 0; i < base->n; i++) {
		if (!covers(&base->v[i], e)) continue;
		if (hits < MERGE_MAX_PARTS) parts[hits] = i;
		hits++;
		hit = i;
		if (base->v[i].conf > best) best = base->v[i].conf;
	}
	if (join_fragments(base, parts, hits, e)) return 0;
	if (hits > 0) {
		replace_hit(&base->v[hit], e, hits, best, grabit_ocr_alnum_count(e->text));
		return 0;
	}
	return place_word(base, cap, e, new_block);
}

static bool joined_text(const char *whole, struct grabit_ocr_word *const *parts, size_t n) {
	size_t at = 0, len = strlen(whole);
	for (size_t k = 0; k < n; k++) {
		size_t pl = strlen(parts[k]->text);
		if (at + pl > len || strncasecmp(whole + at, parts[k]->text, pl) != 0) return false;
		at += pl;
	}
	return at == len;
}

static int split_one(struct grabit_ocr_words *base, size_t *cap, size_t i, struct grabit_ocr_words *extra) {
	struct grabit_ocr_word *parts[MERGE_SPLIT_MAX];
	size_t n = 0;
	float sum = 0;
	for (size_t j = 0; j < extra->n; j++) {
		struct grabit_ocr_word *e = &extra->v[j];
		if (!e->text || !within(e, &base->v[i], 75)) continue;
		if (n == MERGE_SPLIT_MAX || grabit_ocr_alnum_count(e->text) == 0) return 0;
		size_t k = n++;
		for (; k > 0 && parts[k - 1]->x > e->x; k--)
			parts[k] = parts[k - 1];
		parts[k] = e;
		sum += e->conf;
	}
	if (n < 2 || sum < base->v[i].conf * (float)n || !joined_text(base->v[i].text, parts, n)) return 0;
	struct grabit_ocr_word b = base->v[i];
	free(b.text);
	for (size_t k = 0; k < n; k++) {
		struct grabit_ocr_word w = *parts[k];
		w.block = b.block;
		w.par = b.par;
		w.line = b.line;
		if (k == 0) {
			base->v[i] = w;
		} else if (insert_at(base, cap, i + k, &w) != 0) {
			return -1;
		}
		parts[k]->text = NULL;
	}
	return (int)n - 1;
}

static int split_joined(struct grabit_ocr_words *base, size_t *cap, struct grabit_ocr_words *extra) {
	for (size_t i = 0; i < base->n; i++) {
		int rc = split_one(base, cap, i, extra);
		if (rc < 0) return -1;
		i += (size_t)rc;
	}
	return 0;
}

static bool merge_before(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	bool sa = !a->text || !grabit_ocr_alnum_count(a->text);
	bool sb = !b->text || !grabit_ocr_alnum_count(b->text);
	return sa != sb ? sb : a->conf > b->conf;
}

static size_t *merge_order(const struct grabit_ocr_words *extra) {
	size_t *order = malloc((extra->n ? extra->n : 1) * sizeof *order);
	for (size_t i = 0; order && i < extra->n; i++) {
		size_t j = i;
		for (; j > 0 && merge_before(&extra->v[i], &extra->v[order[j - 1]]); j--)
			order[j] = order[j - 1];
		order[j] = i;
	}
	return order;
}

static bool mergeable(const struct grabit_ocr_word *e) {
	return e->text && e->w > 0 && e->h > 0 && (e->conf >= MERGE_MIN_CONF || e->votes >= 2);
}

int grabit_ocr_words_merge(struct grabit_ocr_words *base, struct grabit_ocr_words *extra) {
	size_t cap = base->n;
	int rc = split_joined(base, &cap, extra), new_block = 1;
	for (size_t i = 0; i < base->n; i++)
		if (base->v[i].block >= new_block) new_block = base->v[i].block + 1;
	size_t *order = merge_order(extra);
	if (!order) rc = -1;
	for (size_t i = 0; rc == 0 && i < extra->n; i++)
		if (mergeable(&extra->v[order[i]])) rc = merge_one(base, &cap, &extra->v[order[i]], new_block);
	free(order);
	grabit_ocr_words_free(extra);
	return rc;
}

void grabit_ocr_words_vote(struct grabit_ocr_words *passes, size_t n) {
	for (size_t p = 0; p < n; p++)
		for (size_t i = 0; i < passes[p].n; i++) {
			struct grabit_ocr_word *a = &passes[p].v[i];
			a->votes = 1;
			for (size_t q = 0; q < n; q++) {
				for (size_t j = 0; q != p && j < passes[q].n; j++)
					if (same_word(a, &passes[q].v[j])) {
						a->votes++;
						break;
					}
			}
		}
}
