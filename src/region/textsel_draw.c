// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel.h"

#include "cairo_util.h"
#include "region/toolbar_internal.h"
#include "region/wlr_state.h"
#include "ui/widgets.h"
#include "ui_colors.h"
#include "ui_theme.h"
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
#define TS_CARD_FONT 14.0
#define TS_LABEL_FONT 13.0
#define TS_PAD 8
#define TS_BAR_H 4
#define TS_BAR_W 140
#define TS_BAR_GAP 12

struct drect {
	double x, y, w, h;
};

static struct drect to_dev(const struct ro_output *o, struct rect r) {
	double S = o->scale;
	return (struct drect){(r.x - o->go->x) * S, (r.y - o->go->y) * S, r.w * S, r.h * S};
}

static double text_w(const char *text) {
	return ui_text_width(ui_measure_cr(), text, TS_LABEL_FONT, CAIRO_FONT_WEIGHT_NORMAL);
}

static double label_w(const char *text) {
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

static double status_text(const struct ro_state *st, char *buf, size_t cap, double max_w) {
	snprintf(buf, cap, "%s", st->ts.note);
	return ui_text_ellipsize(ui_measure_cr(), buf, TS_LABEL_FONT, CAIRO_FONT_WEIGHT_NORMAL, max_w);
}

static bool status_row(const struct ro_state *st, struct rect *out) {
	struct rect t, span;
	if (!st->ts.on || !region_toolbar_style_rect(st, &span)) return false;
	region_toolbar_rect(st, NULL, &t.x, &t.y, &t.w, &t.h);
	if (t.w <= 0) return false;
	int32_t bx, by, bw, bh;
	toolbar_btn_rect_local(TB_CANCEL, t.w, &bx, &by, &bw, &bh);
	int32_t x0 = span.x + TS_BTN_GAP, x1 = t.x + bx + bw;
	*out = (struct rect){x0, t.y + t.h - TB_STATUS_H, x1 - x0, TB_STATUS_H};
	return out->w > 0;
}

static bool hits_toolbar(const struct ro_state *st, struct rect r) {
	if (!region_toolbar_visible(st)) return false;
	struct rect t;
	region_toolbar_rect(st, NULL, &t.x, &t.y, &t.w, &t.h);
	return t.w > 0 && rects_overlap(rect_inflate(t, 4), r);
}

static const char *btn_label(enum ts_btn b) {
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
	return (int32_t)ceil(label_w(btn_label(b))) + 20;
}

static int32_t card_w(struct rect b) {
	int32_t w = b.w - TS_EDGE * 4;
	if (w > TS_CARD_W) w = TS_CARD_W;
	if (w < 160) w = b.w - TS_EDGE * 2 < 160 ? b.w - TS_EDGE * 2 : 160;
	return w > 1 ? w : 1;
}

bool textsel_card_rect(const struct ro_state *st, struct rect *out) {
	const struct ro_textsel *ts = &st->ts;
	if (!ts->on || !textsel_card_open(ts) || !st->has_selection) return false;
	struct rect s = sel_ui(st);
	struct rect b = ui_bounds(st, s);
	int32_t w = card_w(b);
	size_t n = ts->card_n ? ts->card_n : 1;
	int32_t h = TS_CARD_HEAD + (int32_t)(n * TS_CARD_LINE) + TS_PAD;
	int32_t max_h = b.h * 6 / 10;
	if (max_h < TS_CARD_MIN_H) max_h = TS_CARD_MIN_H;
	if (max_h > b.h - TS_EDGE * 2) max_h = b.h - TS_EDGE * 2;
	if (h > max_h) h = max_h;
	if (h < 1) h = 1;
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
		double full = ui_text_advance_n(cr, t, len);
		double k = full > 0 ? ts->boxes[i].w / full : 0;
		for (size_t c = 0; c < len;) {
			size_t next = grabit_utf8_next(t, len, c);
			double x = full > 0 ? ui_text_advance_n(cr, t, next) * k : (double)ts->boxes[i].w * next / len;
			for (size_t m = c + 1; m <= next; m++)
				xs[m] = x;
			c = next;
		}
	}
	return 0;
}

double textsel_char_x(const struct ro_textsel *ts, size_t w, size_t c) {
	return ts->cx[ts->cx_off[w] + c];
}

struct wrap {
	struct ro_textsel *ts;
	size_t cap;
};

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

static int wrap_para(struct wrap *wr, cairo_t *cr, size_t start, size_t end, double max) {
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

static int index_lines(struct ro_textsel *ts, cairo_t *cr) {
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
		for (size_t j = 0; j < l->len;) {
			size_t next = grabit_utf8_next(p, l->len, j);
			double w = ui_text_advance_n(cr, p, next);
			for (size_t k = j + 1; k <= next; k++)
				xs[k] = w;
			j = next;
		}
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
		if (wrap_para(&wr, cr, p, ce, max) != 0) break;
		if (!nl) break;
		p = e + 1;
	}
	if (index_lines(ts, cr) != 0) ts->card_n = 0;
}

static const double *line_xs(const struct ro_textsel *ts, const struct ro_card_line *l) {
	return ts->card_xs + (l->text - ts->card_buf);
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
	const double *xs = line_xs(ts, l);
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

static void path_word(cairo_t *cr, struct rect r, double inset) {
	grabit_cairo_rect_r(cr, r.x + inset, r.y + inset, r.w - inset * 2, r.h - inset * 2, 2.0);
}

static void sel_band(cairo_t *cr, const struct ro_textsel *ts, struct ts_pos lo,
					 struct ts_pos hi, struct rect view) {
	for (int32_t i = lo.w; i <= hi.w; i++) {
		struct rect b = ts->boxes[i], g = ts->segs[ts->seg_of[i]];
		if (!rects_overlap(b, view)) continue;
		size_t len = strlen(ts->words.v[i].text);
		double x0 = b.x + (i == lo.w ? textsel_char_x(ts, (size_t)i, lo.c) : 0);
		double x1 = b.x + (i == hi.w ? textsel_char_x(ts, (size_t)i, hi.c) : b.w);
		bool more = i + 1 < hi.w || hi.c > 0;
		if (i < hi.w && more && ts->seg_of[i + 1] == ts->seg_of[i] && (i != lo.w || lo.c < len))
			x1 = fmax(x1, ts->boxes[i + 1].x);
		if (x1 > x0) cairo_rectangle(cr, x0, g.y - 1, x1 - x0, g.h + 2);
	}
}

static void draw_pick(cairo_t *cr, const struct ro_textsel *ts, double px) {
	bool busy = textsel_part_busy(ts);
	struct rect r = ts->boxing ? ts->pick : ts->scan_area;
	if ((!ts->boxing && !busy) || r.w <= 0 || r.h <= 0) return;
	cairo_save(cr);
	cairo_rectangle(cr, r.x, r.y, r.w, r.h);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.12);
	cairo_fill_preserve(cr);
	double dash[] = {4 * px, 3 * px};
	cairo_set_dash(cr, dash, 2, 0);
	cairo_set_line_width(cr, px);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.9);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void textsel_render_marks(cairo_t *cr, const struct ro_output *o) {
	const struct ro_textsel *ts = &o->st->ts;
	if (!ts->on || !o->st->has_selection) return;
	struct rect view = rect_inflate(o->area, 8);
	if (!rects_overlap(ts->area, view)) return;
	double px = 1.0 / (o->vs > 0 ? o->vs : 1.0);
	if (!ts->segs) {
		draw_pick(cr, ts, px);
		return;
	}
	cairo_save(cr);
	cairo_rectangle(cr, ts->area.x - 8, ts->area.y - 8, ts->area.w + 16, ts->area.h + 16);
	cairo_clip(cr);
	cairo_push_group(cr);
	cairo_set_source_rgba(cr, GUI_C_SHADE, REGION_DIM_A);
	cairo_rectangle(cr, ts->area.x, ts->area.y, ts->area.w, ts->area.h);
	cairo_fill(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	for (size_t i = 0; i < ts->n_segs; i++)
		if (rects_overlap(ts->segs[i], view)) path_word(cr, rect_inflate(ts->segs[i], 3), 0);
	cairo_fill(cr);
	cairo_pop_group_to_source(cr);
	cairo_paint(cr);
	cairo_set_line_width(cr, px);
	for (size_t i = 0; i < ts->n_segs; i++)
		if ((int32_t)i != ts->hover_seg && rects_overlap(ts->segs[i], view))
			path_word(cr, rect_inflate(ts->segs[i], 3), px / 2);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.45);
	cairo_stroke(cr);
	if (ts->hover_seg >= 0 && (size_t)ts->hover_seg < ts->n_segs) {
		path_word(cr, rect_inflate(ts->segs[ts->hover_seg], 3), px / 2);
		cairo_set_source_rgba(cr, GUI_C_INK, 0.95);
		cairo_stroke(cr);
	}
	if (textsel_has_sel(ts)) {
		struct ts_pos lo, hi;
		textsel_sel_order(ts, &lo, &hi);
		sel_band(cr, ts, lo, hi, view);
		cairo_set_source_rgba(cr, GUI_C_INK, 0.3);
		cairo_fill(cr);
	}
	draw_pick(cr, ts, px);
	cairo_restore(cr);
}

static void draw_label(cairo_t *cr, const char *text, double x, double cy, double size,
					   cairo_font_weight_t weight, double alpha) {
	ui_set_font(cr, size, weight);
	cairo_font_extents_t fe;
	cairo_font_extents(cr, &fe);
	cairo_set_source_rgba(cr, GUI_C_TEXT, alpha);
	cairo_move_to(cr, x, cy + (fe.ascent - fe.descent) / 2);
	ui_show_text(cr, text);
}

static void draw_btn(cairo_t *cr, const struct ro_output *o, enum ts_btn b) {
	const struct ro_state *st = o->st;
	struct rect r;
	textsel_btn_rect(st, b, &r);
	if (r.w <= 0) return;
	double S = o->scale;
	struct drect d = to_dev(o, r);
	bool on = textsel_btn_enabled(st, b);
	static const double RAISED[] = {GUI_C_RAISED};
	bool held = (st->ts.pressed == b && st->ts.hover == b) || (b == TS_BTN_AREA && st->ts.picking);
	grabit_ui_button_source(cr, RAISED, on ? 0.94 : 0.5, on && st->ts.hover == b, on && held);
	grabit_cairo_rect_r(cr, d.x, d.y, d.w, d.h, grabit_ui_radius(GUI_R_BTN) * S);
	cairo_fill(cr);
	const char *label = btn_label(b);
	bool close = b == TS_BTN_CARD_CLOSE;
	double lw = close ? ui_text_width(cr, label, 16.0 * S, CAIRO_FONT_WEIGHT_NORMAL)
					  : label_w(label) * S;
	draw_label(cr, label, d.x + (d.w - lw) / 2, d.y + d.h / 2, (close ? 16.0 : TS_LABEL_FONT) * S,
			   CAIRO_FONT_WEIGHT_NORMAL, on ? 1.0 : 0.45);
}

static void draw_card(cairo_t *cr, const struct ro_output *o, struct rect c) {
	const struct ro_textsel *ts = &o->st->ts;
	double S = o->scale;
	struct drect d = to_dev(o, c);
	grabit_ui_panel(cr, d.x, d.y, d.w, d.h, S);
	char title[64];
	if (ts->translation)
		snprintf(title, sizeof title, "Translation (%s)", ts->tr_target);
	else
		snprintf(title, sizeof title, "Translating to %s...", ts->tr_target);
	draw_label(cr, title, d.x + TS_PAD * S, d.y + TS_CARD_HEAD * S / 2, TS_LABEL_FONT * S,
			   CAIRO_FONT_WEIGHT_BOLD, 0.9);
	draw_btn(cr, o, TS_BTN_CARD_CLOSE);
	if (!ts->card_n) return;

	double top = d.y + TS_CARD_HEAD * S;
	cairo_save(cr);
	cairo_rectangle(cr, d.x, top, d.w, (c.h - TS_CARD_HEAD - TS_PAD / 2.0) * S);
	cairo_clip(cr);
	ui_set_font(cr, TS_CARD_FONT * S, CAIRO_FONT_WEIGHT_NORMAL);
	cairo_font_extents_t fe;
	cairo_font_extents(cr, &fe);
	size_t lo, hi;
	textsel_span(ts->card_a, ts->card_b, &lo, &hi);
	double lh = TS_CARD_LINE * S;
	double tx = d.x + TS_PAD * S;
	for (size_t i = 0; i < ts->card_n; i++) {
		const struct ro_card_line *l = &ts->card_lines[i];
		double ly = top + i * lh - ts->card_scroll * S;
		if (ly + lh < top || ly > d.y + d.h) continue;
		size_t end = l->off + l->len;
		bool past = hi > end;
		if (hi > lo && lo <= end && hi >= l->off && (lo < end || past)) {
			const double *xs = line_xs(ts, l);
			size_t a = lo > l->off ? lo - l->off : 0;
			size_t e = past ? l->len : hi - l->off;
			double ax = xs[a] * S;
			double ex = xs[e] * S + (past ? fe.max_x_advance / 3 : 0);
			if (ex > ax) {
				cairo_set_source_rgba(cr, GUI_C_INK, 0.25);
				cairo_rectangle(cr, tx + ax, ly + S, ex - ax, lh - 2 * S);
				cairo_fill(cr);
			}
		}
		cairo_set_source_rgba(cr, GUI_C_TEXT, 1.0);
		cairo_move_to(cr, tx, ly + (lh + fe.ascent - fe.descent) / 2);
		ui_show_text(cr, l->text);
	}
	double text_h = c.h - TS_CARD_HEAD - TS_PAD;
	double content = ts->card_n * TS_CARD_LINE;
	if (text_h > 0 && content > text_h) {
		double th = text_h * text_h / content;
		if (th < 16) th = 16;
		if (th > text_h) th = text_h;
		double ty = top + ts->card_scroll / (content - text_h) * (text_h - th) * S;
		cairo_set_source_rgba(cr, GUI_C_TEXT, 0.35);
		grabit_cairo_rect_r(cr, d.x + d.w - 6 * S, ty, 3 * S, th * S, 1.5 * S);
		cairo_fill(cr);
	}
	cairo_restore(cr);
}

static void draw_status(cairo_t *cr, const struct ro_output *o) {
	const struct ro_state *st = o->st;
	struct rect r;
	if (!status_row(st, &r)) return;
	double S = o->scale;
	struct drect d = to_dev(o, r);
	double x0 = d.x, x1 = d.x + d.w, cy = d.y + (TB_STATUS_H - TB_PAD + 4) * S / 2;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.1);
	cairo_rectangle(cr, x0, d.y, x1 - x0, S);
	cairo_fill(cr);
	bool busy = st->ts.scan.pid > 0;
	int32_t bar_w = busy ? i32min(TS_BAR_W, r.w / 3) : 0;
	int32_t text_w = r.w - (busy ? bar_w + TS_BAR_GAP : 0);
	if (st->ts.note[0] && text_w > 0) {
		char buf[sizeof st->ts.note + 4];
		status_text(st, buf, sizeof buf, text_w);
		draw_label(cr, buf, x0, cy, TS_LABEL_FONT * S, CAIRO_FONT_WEIGHT_NORMAL, 0.75);
	}
	if (!busy || bar_w <= 0) return;
	double bw = bar_w * S, bh = TS_BAR_H * S, bx = x1 - bw, by = cy - bh / 2;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.2);
	grabit_cairo_rect_r(cr, bx, by, bw, bh, bh / 2);
	cairo_fill(cr);
	double fill = bw * textsel_progress(&st->ts);
	if (fill < bh) fill = bh;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.9);
	grabit_cairo_rect_r(cr, bx, by, fill, bh, bh / 2);
	cairo_fill(cr);
}

void textsel_render_toolbar(cairo_t *cr, const struct ro_output *o) {
	const struct ro_state *st = o->st;
	struct rect span;
	if (!st->ts.on || !region_toolbar_style_rect(st, &span)) return;
	cairo_save(cr);
	ui_font_options(cr);
	draw_status(cr, o);
	for (enum ts_btn b = TS_BTN_TRANSLATE; b < TS_BTN_CARD_CLOSE; b++)
		draw_btn(cr, o, b);
	cairo_restore(cr);
}

void textsel_card_clamp(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct rect card;
	if (!textsel_card_rect(st, &card)) return;
	double max = ts->card_n * TS_CARD_LINE - (card.h - TS_CARD_HEAD - TS_PAD);
	if (ts->card_scroll > max) ts->card_scroll = max;
	if (ts->card_scroll < 0) ts->card_scroll = 0;
}

void textsel_render_chrome(cairo_t *cr, const struct ro_output *o) {
	struct ro_state *st = o->st;
	struct rect r;
	if (!st->ts.on || !textsel_card_rect(st, &r) || !grabit_output_overlaps(o->go, r)) return;
	if (st->ts.translation && card_w(ui_bounds(st, sel_ui(st))) != st->ts.card_wrap_w) {
		textsel_card_layout(st);
		if (!textsel_card_rect(st, &r)) return;
	}
	textsel_card_clamp(st);
	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	ui_font_options(cr);
	draw_card(cr, o, r);
	cairo_restore(cr);
}
