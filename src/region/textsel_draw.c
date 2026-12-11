// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "region/toolbar_internal.h"
#include "region/wlr_state.h"
#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "wl/wl.h"

#include <math.h>
#include <string.h>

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
	const char *label = textsel_btn_label(b);
	bool close = b == TS_BTN_CARD_CLOSE;
	double lw = close ? ui_text_width(cr, label, 16.0 * S, CAIRO_FONT_WEIGHT_NORMAL)
					  : textsel_label_w(label) * S;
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
			const double *xs = textsel_line_xs(ts, l);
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
		double th = fmin(fmax(text_h * text_h / content, 16), text_h);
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
	if (!textsel_status_rect(st, &r)) return;
	double S = o->scale;
	struct drect d = to_dev(o, r);
	double cy = d.y + (TB_STATUS_H - TB_PAD + 4) * S / 2;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.1);
	cairo_rectangle(cr, d.x, d.y, d.w, S);
	cairo_fill(cr);
	bool busy = st->ts.scan.pid > 0;
	int32_t bar_w = busy ? i32min(TS_BAR_W, r.w / 3) : 0;
	int32_t text_w = r.w - (busy ? bar_w + TS_BAR_GAP : 0);
	if (st->ts.note[0] && text_w > 0) {
		char buf[sizeof st->ts.note + 4];
		snprintf(buf, sizeof buf, "%s", st->ts.note);
		ui_text_ellipsize(ui_measure_cr(), buf, TS_LABEL_FONT, CAIRO_FONT_WEIGHT_NORMAL, text_w);
		draw_label(cr, buf, d.x, cy, TS_LABEL_FONT * S, CAIRO_FONT_WEIGHT_NORMAL, 0.75);
	}
	if (!busy || bar_w <= 0) return;
	double bw = bar_w * S, bh = TS_BAR_H * S, bx = d.x + d.w - bw, by = cy - bh / 2;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.2);
	grabit_cairo_rect_r(cr, bx, by, bw, bh, bh / 2);
	cairo_fill(cr);
	double fill = fmax(bw * textsel_progress(&st->ts), bh);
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

void textsel_render_chrome(cairo_t *cr, const struct ro_output *o) {
	struct ro_state *st = o->st;
	struct rect r;
	if (!st->ts.on || !textsel_card_rect(st, &r) || !grabit_output_overlaps(o->go, r)) return;
	if (textsel_card_stale(st)) {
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
