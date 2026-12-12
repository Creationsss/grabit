// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ocr/words_internal.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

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
	if (grabit_ocr_words_push(w, cap, word) != 0) return -1;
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
