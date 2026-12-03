// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "ocr/words_internal.h"

#include "util/util.h"

#include <stdlib.h>
#include <string.h>

#define WORD_MIN_CONF 40.0f
#define WORD_KEEP_CONF 93.0f
#define WORD_STRONG_CONF 85.0f
#define WORD_SOLID_CONF 80.0f
#define WORD_AGREE_CONF 75.0f
#define WORD_SHORT_CONF 50.0f
#define WORD_AGREE_MIN_CONF 25.0f
#define WORD_TRUST_VOTES 3
#define WORD_ANCHOR_HITS 2
#define WORD_ANCHOR_REACH 3

struct prune_ctx {
	const struct grabit_ocr_words *w;
	const struct grabit_ocr_prune *opt;
	size_t *an;
	size_t *parent;
	size_t *group;
	int32_t ref;
};

static bool digit(char c) {
	return c >= '0' && c <= '9';
}

static size_t currency_len(const unsigned char *p, size_t n) {
	if (n >= 2 && p[0] == 0xC2 && p[1] >= 0xA2 && p[1] <= 0xA5) return 2;
	if (n >= 3 && p[0] == 0xE2 && ((p[1] == 0x82 && p[2] >= 0xA0) || (p[1] == 0x83 && p[2] <= 0x8F))) return 3;
	return 0;
}

static bool numeric(const char *s) {
	size_t len = strlen(s), i = 0;
	while (i < len && strchr("+-($#", s[i]))
		i++;
	i += currency_len((const unsigned char *)s + i, len - i);
	while (len > i && strchr("%)", s[len - 1]))
		len--;
	if (i >= len || !digit(s[i]) || !digit(s[len - 1])) return false;
	for (size_t k = i + 1; k < len; k++)
		if (!digit(s[k]) && (!strchr(".,:/", s[k]) || !digit(s[k - 1]))) return false;
	return true;
}

static bool tall_text(const char *s) {
	for (; *s; s++)
		if (digit(*s) || (*s >= 'A' && *s <= 'Z') || strchr("bdfhklt$%#&@", *s)) return true;
	return false;
}

static bool mark_within(const struct grabit_ocr_word *m, const struct grabit_ocr_word *o) {
	int32_t cy = m->y + m->h / 2;
	return m->h < o->h && m->w * 4 >= m->h && cy >= o->y && cy <= o->y + o->h;
}

static bool touching(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b, size_t an_a,
					 size_t an_b) {
	int32_t mh = a->h < b->h ? a->h : b->h, xh = a->h > b->h ? a->h : b->h;
	int32_t gap = grabit_ocr_h_gap(a, b);
	if (!grabit_ocr_same_row(a, b)) return false;
	if (gap * 5 <= mh * 4) return true;
	bool sized = an_a && an_b ? xh * 2 <= mh * 3 : (an_a ? mark_within(b, a) : an_b && mark_within(a, b));
	return sized && gap * 2 <= xh * 3;
}

static size_t find_root(size_t *parent, size_t i) {
	while (parent[i] != i)
		i = parent[i] = parent[parent[i]];
	return i;
}

static bool too_wide(const struct grabit_ocr_word *x, size_t cps) {
	return (int64_t)x->w * 2 > (int64_t)x->h * 5 * (int64_t)(cps ? cps : 1);
}

static bool mostly_symbols(const char *s, size_t an, size_t cps) {
	return cps >= 4 && an * 3 < cps && !numeric(s);
}

static bool sandwiched(const struct grabit_ocr_words *w, const struct grabit_ocr_word *e) {
	bool left = false, right = false;
	int32_t mid = e->x + e->w / 2;
	for (size_t i = 0; i < w->n && !(left && right); i++) {
		const struct grabit_ocr_word *o = &w->v[i];
		if (o == e || !grabit_ocr_beside(o, e) || o->h * 6 < e->h * 5 || !grabit_ocr_alnum_count(o->text))
			continue;
		if (grabit_ocr_h_gap(o, e) * 2 > o->h * 3) continue;
		left |= o->x + o->w <= mid;
		right |= o->x >= mid;
	}
	return left && right;
}

static bool hugs(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *a = &c->w->v[i];
	for (size_t j = 0; j < c->w->n; j++) {
		const struct grabit_ocr_word *o = &c->w->v[j];
		if (j == i || !c->an[j] || a->h * 10 > o->h * 11 || !grabit_ocr_same_row(a, o)) continue;
		if (grabit_ocr_h_gap(a, o) * 5 <= o->h * 6) return true;
	}
	return false;
}

static bool icon_like(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	bool left = false, right = false, taller = false;
	for (size_t j = 0; j < c->w->n; j++) {
		const struct grabit_ocr_word *o = &c->w->v[j];
		if (j == i || !touching(x, o, c->an[i], c->an[j])) continue;
		if (o->x < x->x)
			left = true;
		else
			right = true;
		taller |= (int64_t)x->h * 10 >= (int64_t)o->h * 11;
	}
	return left != right && taller;
}

static bool drop_mark(const struct prune_ctx *c, size_t i, bool unsure) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	float sym = c->opt->symbol_conf;
	if (x->conf < WORD_MIN_CONF || icon_like(c, i)) return true;
	if (unsure && mostly_symbols(x->text, 0, grabit_utf8_count(x->text))) return true;
	if (grabit_ocr_is_bar(x->text)) return x->conf < sym;
	if (sandwiched(c->w, x)) return false;
	return x->conf < sym || !(c->opt->lone || hugs(c, i));
}

static bool anchored(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *a = &c->w->v[i];
	if (c->an[i] < 3 || c->an[i] * 5 < grabit_utf8_count(a->text) * 2) return false;
	int line = 0, row = 0;
	bool linked = false;
	for (size_t j = 0; j < c->w->n; j++) {
		const struct grabit_ocr_word *o = &c->w->v[j];
		int32_t mh = a->h < o->h ? a->h : o->h, xh = a->h > o->h ? a->h : o->h;
		if (j == i || !grabit_ocr_same_row(a, o) || xh * 2 > mh * 3) continue;
		linked |= grabit_ocr_h_gap(a, o) <= xh * WORD_ANCHOR_REACH;
		if (o->conf < WORD_STRONG_CONF || c->an[j] < 2) continue;
		row++;
		line += grabit_ocr_same_line(a, o);
	}
	return line >= WORD_ANCHOR_HITS || (linked && row >= WORD_ANCHOR_HITS);
}

static bool dwarfed(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	int32_t cy = x->y + x->h / 2;
	for (size_t j = 0; j < c->w->n; j++) {
		const struct grabit_ocr_word *o = &c->w->v[j];
		bool mate = cy >= o->y && cy <= o->y + o->h;
		if (j != i && c->an[j] >= 3 && mate && o->h >= x->h * 2 && grabit_ocr_h_gap(o, x) <= o->h * 4)
			return true;
	}
	return false;
}

static bool aligned_with(const struct grabit_ocr_word *x, const struct grabit_ocr_word *o) {
	int32_t slop = x->h / 5 > 2 ? x->h / 5 : 2;
	return tall_text(o->text) && abs(o->y - x->y) <= slop && x->h * 4 >= o->h * 3 &&
		   x->h * 4 <= o->h * 5 + 8;
}

static bool row_aligned(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	if (!tall_text(x->text)) return false;
	for (size_t j = 0; j < c->w->n; j++)
		if (j != i && c->an[j] >= 3 && aligned_with(x, &c->w->v[j])) return true;
	return false;
}

static bool short_ok(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	bool sized = c->ref > 0 && x->h * 10 >= c->ref * 6 && x->h * 10 <= c->ref * 16;
	if (x->votes >= 2 && x->conf >= WORD_SHORT_CONF && sized) return true;
	if (c->opt->passes > 1 && x->votes >= c->opt->passes && x->conf >= WORD_AGREE_CONF) return true;
	return x->conf >= WORD_SHORT_CONF && row_aligned(c, i);
}

static bool drop_alnum(const struct prune_ctx *c, size_t i, bool unsure) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	size_t an = c->an[i], cps = grabit_utf8_count(x->text), group = c->group[find_root(c->parent, i)];
	int all = c->opt->passes;
	bool agreed = all > 1 && x->votes >= all && an >= 3 && x->conf >= WORD_AGREE_MIN_CONF;
	if (x->conf < WORD_MIN_CONF && !agreed && !anchored(c, i)) return true;
	if (group == 0) return true;
	if (an <= 2 && group <= 2 && (dwarfed(c, i) || (unsure && !short_ok(c, i)))) return true;
	if (unsure && cps == 1 && icon_like(c, i)) return true;
	return unsure && (too_wide(x, cps) || mostly_symbols(x->text, an, cps));
}

static int cmp_i32(const void *a, const void *b) {
	int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
	return (x > y) - (x < y);
}

static int32_t solid_height(const struct grabit_ocr_words *w, const size_t *an) {
	int32_t *hs = malloc((w->n ? w->n : 1) * sizeof *hs);
	size_t m = 0;
	if (!hs) return 0;
	for (size_t i = 0; i < w->n; i++)
		if (an[i] >= 3 && w->v[i].conf >= WORD_SOLID_CONF) hs[m++] = w->v[i].h;
	qsort(hs, m, sizeof *hs, cmp_i32);
	int32_t r = m ? hs[m / 2] : 0;
	free(hs);
	return r;
}

static bool trusted(const struct grabit_ocr_word *x) {
	if (x->conf < WORD_STRONG_CONF) return false;
	return x->votes >= WORD_TRUST_VOTES || (grabit_utf8_count(x->text) >= 2 && numeric(x->text));
}

static void link_groups(struct prune_ctx *c) {
	size_t n = c->w->n;
	for (size_t i = 0; i < n; i++) {
		c->parent[i] = i;
		c->an[i] = grabit_ocr_alnum_count(c->w->v[i].text);
	}
	for (size_t i = 0; i < n; i++)
		for (size_t j = i + 1; j < n; j++)
			if (touching(&c->w->v[i], &c->w->v[j], c->an[i], c->an[j]))
				c->parent[find_root(c->parent, i)] = find_root(c->parent, j);
	for (size_t i = 0; i < n; i++)
		c->group[find_root(c->parent, i)] += c->an[i];
}

static bool drop_word(const struct prune_ctx *c, size_t i) {
	const struct grabit_ocr_word *x = &c->w->v[i];
	bool unsure = x->conf < WORD_KEEP_CONF && !trusted(x);
	if (x->votes < 2 && x->conf < c->opt->solo_conf) return true;
	if (!c->opt->lone && !c->opt->sparse && !c->ref && x->conf < WORD_KEEP_CONF && !(numeric(x->text) && x->conf >= WORD_STRONG_CONF))
		return true;
	return c->an[i] ? drop_alnum(c, i, unsure) : drop_mark(c, i, unsure);
}

void grabit_ocr_words_prune(struct grabit_ocr_words *w, const struct grabit_ocr_prune *opt) {
	size_t n = w->n, sz = n ? n : 1;
	struct prune_ctx c = {
		.w = w,
		.opt = opt,
		.an = malloc(sz * sizeof *c.an),
		.parent = malloc(sz * sizeof *c.parent),
		.group = calloc(sz, sizeof *c.group),
	};
	bool *cut = calloc(sz, sizeof *cut);
	if (c.an && c.parent && c.group && cut) {
		link_groups(&c);
		c.ref = solid_height(w, c.an);
		for (size_t i = 0; i < n; i++)
			cut[i] = drop_word(&c, i);
		size_t k = 0;
		for (size_t i = 0; i < n; i++) {
			if (cut[i])
				free(w->v[i].text);
			else
				w->v[k++] = w->v[i];
		}
		w->n = k;
	}
	free(c.an);
	free(c.parent);
	free(c.group);
	free(cut);
}
