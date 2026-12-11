// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "ui/widgets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool words_match(const char *query, const struct history_entry *e) {
	char q[UI_TEXT_MAX];
	snprintf(q, sizeof q, "%s", query);
	char *save = NULL;
	for (char *w = strtok_r(q, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
		const char *name = set_hist_name(e);
		bool hit = (name && strcasestr(name, w)) || (e->url && strcasestr(e->url, w)) ||
				   (e->path && strcasestr(e->path, w)) || (e->service && strcasestr(e->service, w));
		if (!hit) return false;
	}
	return true;
}

static time_t midnight(time_t now, int days_back) {
	struct tm tm;
	localtime_r(&now, &tm);
	tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
	tm.tm_mday -= days_back;
	tm.tm_isdst = -1;
	return mktime(&tm);
}

static bool keep(const struct set_hist_grid *g, size_t i, const struct history_entry *e, time_t now) {
	if (g->type == GT_UPLOADS && e->kind != HISTORY_UPLOAD) return false;
	if (g->type == GT_SAVED && (e->kind != HISTORY_FILE || e->video)) return false;
	if (g->type == GT_RECORDINGS && !e->video) return false;
	if (g->service[0] && (!e->service || strcmp(e->service, g->service) != 0)) return false;
	time_t since = 0;
	if (g->date == GD_TODAY) since = midnight(now, 0);
	if (g->date == GD_WEEK) since = now - 7 * 86400;
	if (g->date == GD_MONTH) since = now - 30 * 86400;
	if (g->date == GD_YEAR) {
		struct tm tm;
		localtime_r(&now, &tm);
		since = midnight(now, tm.tm_yday);
	}
	if (since && (time_t)e->time < since) return false;
	if (g->size != GS_ANY) {
		int64_t b = i < g->n_sizes ? g->sizes[i] : -1, mb = 1024 * 1024;
		if (b < 0) return false;
		if (g->size == GS_SMALL && b >= mb) return false;
		if (g->size == GS_MEDIUM && (b < mb || b > 10 * mb)) return false;
		if (g->size == GS_LARGE && b <= 10 * mb) return false;
	}
	return !g->query.len || words_match(g->query.buf, e);
}

static void group_label(time_t t, time_t now, char *out, size_t n) {
	time_t today = midnight(now, 0);
	if (t >= today)
		snprintf(out, n, "Today");
	else if (t >= midnight(now, 1))
		snprintf(out, n, "Yesterday");
	else if (t >= midnight(now, 6))
		snprintf(out, n, "Past week");
	else {
		struct tm tm;
		localtime_r(&t, &tm);
		strftime(out, n, "%B %Y", &tm);
	}
}

const char *grid_service_label(const struct set_hist_grid *g) {
	return g->service[0] ? g->service : "All services";
}

static void place(cairo_t *cr, struct set_hist_grid *g, size_t stop, const char *label, double pad,
				  double w, double *x, double *y) {
	double bw = ui_text_width(cr, label, 12.5, CAIRO_FONT_WEIGHT_NORMAL) + pad;
	if (*x > SET_BODY_PAD && *x + bw > SET_BODY_PAD + w) {
		*x = SET_BODY_PAD;
		*y += GRID_CHIP_H + 8;
	}
	g->stops[stop] = (struct set_rect){*x, *y, bw, GRID_CHIP_H};
	*x += bw + 6;
}

static void layout_bar(struct set_hist_grid *g, double w) {
	cairo_t *cr = ui_measure_cr();
	memset(g->stops, 0, sizeof g->stops);
	g->stops[GF_SEARCH] = (struct set_rect){SET_BODY_PAD, 0, w, GRID_FIELD_H};
	double x = SET_BODY_PAD, y = GRID_FIELD_H + 10;
	for (int t = 0; t < GT_COUNT; t++)
		place(cr, g, GF_TYPE + (size_t)t, GRID_TYPE_LABELS[t], 24, w, &x, &y);
	x += 10;
	place(cr, g, GF_SERVICE, grid_service_label(g), 38, w, &x, &y);
	place(cr, g, GF_DATE, GRID_DATE_LABELS[g->date], 38, w, &x, &y);
	place(cr, g, GF_SIZE, GRID_SIZE_LABELS[g->size], 38, w, &x, &y);
	if (grid_filtered(g)) place(cr, g, GF_CLEAR, "Clear filters", 24, w, &x, &y);
	g->bar_h = y + GRID_CHIP_H + 16;
}

void grid_relayout(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	double w = set_body_w(st) - SET_BODY_PAD * 2;
	if (!g || (!g->dirty && g->laid_w == w)) return;
	g->dirty = false;
	g->laid_w = w;
	layout_bar(g, w);
	if (st->hist.n == 0) {
		g->bar_h = 0;
		g->typing = false;
		g->focus_stop = SET_NONE;
		memset(g->stops, 0, sizeof g->stops);
	}
	free(g->items);
	free(g->heads);
	g->n_items = g->n_heads = 0;
	size_t n = st->hist.n;
	g->items = calloc(n ? n : 1, sizeof *g->items);
	g->heads = calloc(n ? n : 1, sizeof *g->heads);
	if (!g->items || !g->heads) return;
	time_t now = time(NULL);
	size_t c = w < GRID_TILE * 2 + GRID_GAP ? 1 : (size_t)((w + GRID_GAP) / (GRID_TILE + GRID_GAP)), col = 0;
	double y = 0;
	char last[48] = "";
	for (size_t i = 0; i < n; i++) {
		const struct history_entry *e = &st->hist.v[i];
		if (!keep(g, i, e, now)) continue;
		char label[48];
		group_label((time_t)e->time, now, label, sizeof label);
		if (strcmp(label, last) != 0) {
			if (col) {
				y += GRID_ROW_STEP;
				col = 0;
			}
			struct grid_head *h = &g->heads[g->n_heads++];
			h->y = y;
			snprintf(h->label, sizeof h->label, "%s", label);
			snprintf(last, sizeof last, "%s", label);
			y += GRID_HEAD_H;
		}
		g->items[g->n_items++] =
			(struct grid_item){SET_BODY_PAD + (double)col * (GRID_TILE + GRID_GAP), y, i};
		if (++col == c) {
			col = 0;
			y += GRID_ROW_STEP;
		}
	}
	if (col) y += GRID_ROW_STEP;
	g->body_h = g->n_items ? y : 72;
	if (g->sel != SET_NONE && grid_order_pos(g, g->sel) == SET_NONE) g->sel = SET_NONE;
}

double set_hist_grid_h(struct settings_state *st) {
	grid_relayout(st);
	struct set_hist_grid *g = st->grid;
	return g ? g->bar_h + g->body_h : 64;
}

double grid_items_top(const struct set_hist_grid *g, const struct set_row *r) {
	return r->y + g->bar_h;
}

struct set_rect grid_tile_rect(const struct set_hist_grid *g, const struct set_row *r, size_t pos) {
	return (struct set_rect){g->items[pos].x, grid_items_top(g, r) + g->items[pos].y, GRID_TILE,
							 GRID_TILE};
}

double grid_bar_top(const struct settings_state *st, const struct set_row *r) {
	const struct set_hist_grid *g = st->grid;
	double y = st->body.offset > r->y ? st->body.offset : r->y;
	double max = r->y + r->h - g->bar_h;
	return y > max ? (max > r->y ? max : r->y) : y;
}

size_t grid_tile_at(struct settings_state *st, const struct set_row *r, double bx, double by) {
	struct set_hist_grid *g = st->grid;
	for (size_t i = 0; g && i < g->n_items; i++) {
		struct set_rect t = grid_tile_rect(g, r, i);
		t.h += GRID_CAPTION;
		if (set_rect_contains(&t, bx, by)) return i;
	}
	return SET_NONE;
}

size_t grid_bar_at(struct settings_state *st, const struct set_row *r, double bx, double by) {
	struct set_hist_grid *g = st->grid;
	if (!g || g->bar_h <= 0) return SET_NONE;
	double top = grid_bar_top(st, r);
	if (by < top || by >= top + g->bar_h) return SET_NONE;
	for (size_t i = 0; i < GF_COUNT; i++) {
		struct set_rect s = g->stops[i];
		s.y += top;
		if (set_rect_contains(&s, bx, by)) return i;
	}
	return GF_COUNT;
}

const struct set_row *grid_row(struct settings_state *st, size_t *index) {
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; i < p->n; i++)
		if (p->rows[i]->grid) {
			if (index) *index = i;
			return p->rows[i];
		}
	return NULL;
}
