// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel/internal.h"

#include "region/toolbar/internal.h"
#include "region/wlr_state.h"
#include "ui/widgets.h"
#include "wl/wl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TS_GAP 12
#define TS_EDGE 8
#define TS_BTN_GAP 6
#define TS_CLOSE_W 24
#define TS_CARD_MIN_H 120
#define TS_BTN_H 24
#define TS_CARD_W 380

static double text_w(const char *text) {
	return ui_text_width(ui_measure_cr(), text, TS_LABEL_FONT, CAIRO_FONT_WEIGHT_NORMAL);
}

double textsel_label_w(const char *text) {
	static struct {
		const char *text;
		double w;
	} cache[8];
	for (size_t i = 0; i < sizeof cache / sizeof cache[0]; i++) {
		if (cache[i].text == text) return cache[i].w;
		if (!cache[i].text) {
			cache[i].text = text;
			return cache[i].w = text_w(text);
		}
	}
	return text_w(text);
}

static int32_t to_ui(int32_t v, double origin, double k, int32_t base) {
	return base + (int32_t)lround((v - origin) * k);
}

static struct rect sel_ui(const struct ro_state *st) {
	struct rect r = region_sel_rect(st);
	if (!st->win || st->n_outs == 0) return r;
	const struct ro_output *o = &st->outs[0];
	double k = o->vs / o->scale;
	int32_t x0 = to_ui(r.x, o->vx, k, o->go->x), x1 = to_ui(r.x + r.w, o->vx, k, o->go->x);
	int32_t y0 = to_ui(r.y, o->vy, k, o->go->y), y1 = to_ui(r.y + r.h, o->vy, k, o->go->y);
	return (struct rect){x0, y0, x1 - x0, y1 - y0};
}

static struct rect ui_bounds(const struct ro_state *st, struct rect s) {
	if (st->win) return st->ui_bounds;
	const struct grabit_output *o = grabit_wl_output_at(st->wls, s.x + s.w / 2, s.y + s.h / 2);
	if (!o) o = grabit_wl_primary_output(st->wls);
	struct rect b = st->bounds;
	if (o) grabit_output_rect(o, &b);
	return b;
}

static bool fits(struct rect r, struct rect b) {
	return r.x >= b.x + TS_EDGE && r.y >= b.y + TS_EDGE && r.x + r.w <= b.x + b.w - TS_EDGE &&
		   r.y + r.h <= b.y + b.h - TS_EDGE;
}

bool textsel_status_rect(const struct ro_state *st, struct rect *out) {
	struct rect t, span;
	if (!st->ts.on || !region_toolbar_style_rect(st, &span)) return false;
	region_toolbar_rect(st, &t);
	if (t.w <= 0) return false;
	struct rect c = toolbar_btn_rect_local(TB_CANCEL, t.w);
	int32_t x0 = span.x + TS_BTN_GAP, x1 = t.x + c.x + c.w;
	*out = (struct rect){x0, t.y + t.h - TB_STATUS_H, x1 - x0, TB_STATUS_H};
	return out->w > 0;
}

static bool hits_toolbar(const struct ro_state *st, struct rect r) {
	if (!region_toolbar_visible(st)) return false;
	struct rect t;
	region_toolbar_rect(st, &t);
	return t.w > 0 && rects_overlap(rect_inflate(t, 4), r);
}

const char *textsel_btn_label(enum ts_btn b) {
	static const char *const labels[TS_BTN_COUNT] = {"Translate", "Recheck area", "Recheck all", "\xc3\x97"};
	return labels[b];
}

bool textsel_btn_enabled(const struct ro_state *st, enum ts_btn b) {
	const struct ro_textsel *ts = &st->ts;
	if (b == TS_BTN_TRANSLATE) return ts->words.n > 0 && ts->tr.pid <= 0;
	if (b == TS_BTN_AREA || b == TS_BTN_ALL) return ts->scan.pid <= 0 && ts->area.w > 0 && ts->area.h > 0;
	return b == TS_BTN_CARD_CLOSE;
}

static int32_t btn_w(enum ts_btn b) {
	if (b == TS_BTN_CARD_CLOSE) return TS_CLOSE_W;
	return (int32_t)ceil(textsel_label_w(textsel_btn_label(b))) + 20;
}

static int32_t card_w(struct rect b) {
	int32_t w = i32min(b.w - TS_EDGE * 4, TS_CARD_W);
	if (w < 160) w = i32min(b.w - TS_EDGE * 2, 160);
	return i32max(w, 1);
}

bool textsel_card_rect(const struct ro_state *st, struct rect *out) {
	const struct ro_textsel *ts = &st->ts;
	if (!ts->on || !textsel_card_open(ts) || !st->has_selection) return false;
	struct rect s = sel_ui(st);
	struct rect b = ui_bounds(st, s);
	int32_t w = card_w(b);
	size_t n = ts->card_n ? ts->card_n : 1;
	int32_t h = TS_CARD_HEAD + (int32_t)(n * TS_CARD_LINE) + TS_PAD;
	int32_t max_h = i32min(i32max(b.h * 6 / 10, TS_CARD_MIN_H), b.h - TS_EDGE * 2);
	h = i32max(i32min(h, max_h), 1);
	struct rect tries[] = {
		{s.x + s.w + TS_GAP, s.y, w, h},
		{s.x - w - TS_GAP, s.y, w, h},
		{s.x + (s.w - w) / 2, s.y + s.h + TS_GAP, w, h},
		{s.x + (s.w - w) / 2, s.y - h - TS_GAP, w, h},
		{s.x, s.y + s.h + TS_GAP, w, h},
		{s.x + s.w - w, s.y + s.h + TS_GAP, w, h},
		{s.x, s.y - h - TS_GAP, w, h},
		{s.x + s.w - w, s.y - h - TS_GAP, w, h},
	};
	for (size_t i = 0; i < sizeof tries / sizeof tries[0]; i++) {
		if (fits(tries[i], ui_bounds(st, tries[i])) && !hits_toolbar(st, tries[i])) {
			*out = tries[i];
			return true;
		}
	}
	struct rect inner = rect_inflate(b, -TS_EDGE);
	struct rect corners[] = {
		{s.x + s.w - w - TS_GAP, s.y + s.h - h - TS_GAP, w, h},
		{s.x + s.w - w - TS_GAP, s.y + TS_GAP, w, h},
		{s.x + TS_GAP, s.y + TS_GAP, w, h},
		{s.x + TS_GAP, s.y + s.h - h - TS_GAP, w, h},
	};
	for (size_t i = 0; i < sizeof corners / sizeof corners[0]; i++) {
		*out = rect_clamp_into(corners[i], inner);
		if (!hits_toolbar(st, *out)) return true;
	}
	*out = rect_clamp_into(corners[0], inner);
	return true;
}

void textsel_btn_rect(const struct ro_state *st, enum ts_btn b, struct rect *out) {
	*out = (struct rect){0};
	struct rect r;
	int32_t w = btn_w(b);
	if (b != TS_BTN_CARD_CLOSE) {
		if (!st->ts.on || !region_toolbar_style_rect(st, &r)) return;
		int32_t x = r.x + TS_BTN_GAP;
		for (enum ts_btn k = 0; k < b; k++)
			x += btn_w(k) + TS_BTN_GAP;
		if (x + w > r.x + r.w) return;
		*out = (struct rect){x, r.y + (r.h - TS_BTN_H) / 2, w, TS_BTN_H};
		return;
	}
	if (!textsel_card_rect(st, &r)) return;
	*out = (struct rect){r.x + r.w - TS_PAD - TS_CLOSE_W, r.y + (TS_CARD_HEAD - TS_BTN_H) / 2, w,
						 TS_BTN_H};
}

void textsel_card_layout(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	textsel_card_clear(ts);
	if (!ts->translation) return;
	cairo_t *cr = ui_measure_cr();
	ui_set_font(cr, TS_CARD_FONT, CAIRO_FONT_WEIGHT_NORMAL);
	struct rect s = sel_ui(st);
	ts->card_wrap_w = card_w(ui_bounds(st, s));
	double max = ts->card_wrap_w - TS_PAD * 2;
	struct wrap wr = {ts, 0};
	const char *t = ts->translation;
	size_t n = strlen(t), p = 0;
	while (n > 0 && (t[n - 1] == '\n' || t[n - 1] == '\r'))
		n--;
	while (p <= n) {
		const char *nl = memchr(t + p, '\n', n - p);
		size_t e = nl ? (size_t)(nl - t) : n;
		size_t ce = e > p && t[e - 1] == '\r' ? e - 1 : e;
		if (textsel_wrap_para(&wr, cr, p, ce, max) != 0) break;
		if (!nl) break;
		p = e + 1;
	}
	if (textsel_index_lines(ts, cr) != 0) ts->card_n = 0;
}

bool textsel_card_stale(const struct ro_state *st) {
	return st->ts.translation && card_w(ui_bounds(st, sel_ui(st))) != st->ts.card_wrap_w;
}
