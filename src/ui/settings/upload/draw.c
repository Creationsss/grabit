// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "ui/cairo_util.h"
#include "ui/settings/grid/grid.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "util/util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static double inner_w(const struct settings_state *st) {
	return set_body_w(st) - SET_BODY_PAD * 2;
}

static void upq_go_label(const struct set_upq *q, char *buf, size_t n) {
	char size[32];
	grid_size_text(upq_total(q), size, sizeof size);
	if (q->n == 1)
		snprintf(buf, n, "Upload 1 file (%s)", size);
	else
		snprintf(buf, n, "Upload %zu files (%s)", q->n, size);
}

#define BTN_PAD 28.0
#define BTN_ICON 24.0
#define BTN_PILL 28.0

static double content_w(cairo_t *cr, const char *label, enum upq_glyph g, size_t badge) {
	return ui_text_width(cr, label, 13, CAIRO_FONT_WEIGHT_NORMAL) + (g == UG_NONE ? 0 : BTN_ICON) +
		   (badge ? BTN_PILL : 0);
}

static double button_w(cairo_t *cr, const char *label, enum upq_glyph g, size_t badge) {
	return content_w(cr, label, g, badge) + BTN_PAD;
}

static size_t ok_results(const struct set_upq *q) {
	size_t ok = 0;
	for (size_t i = 0; i < q->n_res; i++)
		ok += !q->res[i].failed;
	return ok;
}

static void copy_all_label(const struct set_upq *q, char *out, size_t n) {
	size_t ok = ok_results(q);
	snprintf(out, n, "Copy %zu link%s", ok, ok == 1 ? "" : "s");
}

static void hidden_label(const struct set_upq *q, size_t shown, char *out, size_t n) {
	snprintf(out, n, "%zu more files hidden", q->n - shown);
}

void upq_layout(cairo_t *cr, struct settings_state *st, const struct set_row *r,
				struct upq_layout *l) {
	struct set_upq *q = st->upq;
	double x = SET_BODY_PAD, w = inner_w(st), y = r->y + 6;
	*l = (struct upq_layout){0};
	l->zone = (struct set_rect){x, y, w, UPQ_ZONE_H};
	if (q->typing || q->input.len > 0) {
		double fw = w - 80 < 460 ? w - 80 : 460;
		l->field = (struct set_rect){x + (w - fw) / 2, y + UPQ_ZONE_H - 52, fw, 32};
	}
	y += UPQ_ZONE_H + 12;
	if (upq_busy(q)) {
		l->bar = (struct set_rect){x, y, w, 24};
		y += 24 + 10;
		l->info = (struct set_rect){x, y, w, 34};
		y += 34 + 12;
	}
	if (q->n_res) {
		double h = 50 + (double)q->n_res * UPQ_RES_ROW + 50;
		l->res = (struct set_rect){x, y, w, h};
		l->res_close = (struct set_rect){x + w - 36, y + 10, 26, 26};
		l->res_rows = y + 50;
		char all[48];
		copy_all_label(q, all, sizeof all);
		double cw = ok_results(q) ? button_w(cr, all, UG_NONE, 0) : 0;
		l->copy_all = (struct set_rect){x + 16, y + h - 44, cw, 32};
		y += h + 12;
	}
	double n = floor((w + UPQ_GAP) / (UPQ_CARD_MIN_W + UPQ_GAP));
	l->cols = n < 1 ? 1 : n > 4 ? 4
								: (size_t)n;
	l->card_w = (w - (double)(l->cols - 1) * UPQ_GAP) / (double)l->cols;
	l->cards_top = y;
	l->shown = q->n < q->shown ? q->n : q->shown;
	size_t rows = (l->shown + l->cols - 1) / l->cols;
	if (rows) y += (double)rows * (UPQ_CARD_H + UPQ_GAP);
	if (l->shown < q->n) {
		double mw = button_w(cr, "Show more", UG_NONE, 0), aw = button_w(cr, "Show all", UG_NONE, 0);
		char hid[64];
		hidden_label(q, l->shown, hid, sizeof hid);
		double tw = ui_text_width(cr, hid, 12.5, CAIRO_FONT_WEIGHT_NORMAL);
		double gx = x + (w - (tw + 12 + mw + 8 + aw)) / 2;
		l->hidden_x = gx;
		l->more = (struct set_rect){gx + tw + 12, y, mw, 26};
		l->all = (struct set_rect){l->more.x + mw + 8, y, aw, 26};
		y += 26 + 12;
	}
	y += 4;
	char label[96];
	upq_go_label(q, label, sizeof label);
	double gw = button_w(cr, label, UG_UPLOAD, 0);
	double ow = button_w(cr, "Options", UG_GEAR, upq_changes(q));
	double cw = button_w(cr, "Clear all", UG_TRASH, 0);
	l->go = (struct set_rect){x + w - gw, y, gw, UPQ_BTN_H};
	l->options = (struct set_rect){l->go.x - 10 - ow, y, ow, UPQ_BTN_H};
	l->clear = (struct set_rect){l->options.x - 10 - cw, y, cw, UPQ_BTN_H};
	y += UPQ_BTN_H + 12;
	l->bottom = y;
}

struct set_rect upq_card(const struct upq_layout *l, size_t i) {
	return (struct set_rect){SET_BODY_PAD + (double)(i % l->cols) * (l->card_w + UPQ_GAP),
							 l->cards_top + (double)(i / l->cols) * (UPQ_CARD_H + UPQ_GAP),
							 l->card_w, UPQ_CARD_H};
}

void upq_res_icons(const struct upq_layout *l, size_t i, struct set_rect *open,
				   struct set_rect *copy) {
	double y = l->res_rows + (double)i * UPQ_RES_ROW;
	*copy = (struct set_rect){l->res.x + l->res.w - 44, y + 1, 28, 28};
	*open = (struct set_rect){copy->x - 32, y + 1, 28, 28};
}

bool upq_popover(const struct settings_state *st, const struct upq_layout *l, struct set_rect *box,
				 struct set_rect *remove) {
	const struct set_upq *q = st->upq;
	if (q->pop >= l->shown || upq_busy(q)) return false;
	struct set_rect c = upq_card(l, q->pop);
	double w = UPQ_POP_W < inner_w(st) ? UPQ_POP_W : inner_w(st);
	double h = 14 + UPQ_POP_PREVIEW + 12 + 20 + 18 + 12 + 30 + 14;
	double x = c.x + c.w / 2 - w / 2;
	if (x < SET_BODY_PAD) x = SET_BODY_PAD;
	if (x + w > SET_BODY_PAD + inner_w(st)) x = SET_BODY_PAD + inner_w(st) - w;
	double y = c.y - 8 - h;
	if (y < st->body.offset + 4) y = c.y + c.h + 8;
	*box = (struct set_rect){x, y, w, h};
	*remove = (struct set_rect){x + 14, y + h - 14 - 30, w - 28, 30};
	return true;
}

static void button(cairo_t *cr, struct set_rect b, const char *label, enum upq_glyph g, bool hot,
				   bool enabled, size_t badge) {
	static const double RAISED[] = {GUI_C_RAISED};
	double a = enabled ? 1.0 : 0.4;
	if (!enabled) cairo_push_group(cr);
	ui_button_draw_color(cr, b.x, b.y, b.w, b.h, NULL, RAISED, enabled && hot, false);
	if (!enabled) {
		cairo_pop_group_to_source(cr);
		cairo_paint_with_alpha(cr, 0.55);
	}
	char n[24] = "";
	if (badge) snprintf(n, sizeof n, "%zu", badge);
	double tw = ui_text_width(cr, label, 13, CAIRO_FONT_WEIGHT_NORMAL);
	double icon = g == UG_NONE ? 0 : BTN_ICON;
	double x = b.x + (b.w - content_w(cr, label, g, badge)) / 2, cy = b.y + b.h / 2;
	cairo_set_source_rgba(cr, GUI_C_TEXT, 0.9 * a);
	upq_glyph(cr, g, x + 8, cy);
	ui_draw_text_fit(cr, x + icon, cy - 9, tw + 2, label, 13, CAIRO_FONT_WEIGHT_NORMAL, a);
	if (!badge) return;
	double px = x + icon + tw + 8;
	grabit_ui_accent(cr, 1.0);
	ui_fill_rect(cr, px, cy - 9, 20, 18, 9);
	double nw = ui_text_width(cr, n, 10.5, CAIRO_FONT_WEIGHT_BOLD);
	ui_draw_text_fit_rgba(cr, px + (20 - nw) / 2, cy - 7.5, 20, n, 10.5, CAIRO_FONT_WEIGHT_BOLD,
						  GUI_C_SHADE, 0.9);
}

static void icon_button(cairo_t *cr, struct set_rect b, bool hot, enum upq_glyph g) {
	if (hot) {
		cairo_set_source_rgba(cr, GUI_C_INK, 0.1);
		ui_fill_rect(cr, b.x, b.y, b.w, b.h, 4);
	}
	cairo_set_source_rgba(cr, GUI_C_TEXT, hot ? 0.95 : 0.7);
	upq_glyph(cr, g, b.x + b.w / 2, b.y + b.h / 2);
}

static void draw_results(struct settings_state *st, cairo_t *cr, const struct upq_layout *l) {
	struct set_upq *q = st->upq;
	struct set_rect p = l->res;
	double rad = grabit_ui_radius(GUI_R_PANEL);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.04);
	ui_fill_rect(cr, p.x, p.y, p.w, p.h, rad);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.14);
	ui_stroke_rect(cr, p.x, p.y, p.w, p.h, rad, 1);
	size_t ok = ok_results(q);
	char title[64];
	snprintf(title, sizeof title, "Uploaded %zu file%s", ok, ok == 1 ? "" : "s");
	ui_draw_text_fit(cr, p.x + 16, p.y + 14, p.w - 60, title, 15, CAIRO_FONT_WEIGHT_BOLD, 0.95);
	icon_button(cr, l->res_close, q->hover == UH_RES_CLOSE, UG_CLOSE);
	for (size_t i = 0; i < q->n_res; i++) {
		const struct upq_result *res = &q->res[i];
		double y = l->res_rows + (double)i * UPQ_RES_ROW;
		struct set_rect open, copy;
		upq_res_icons(l, i, &open, &copy);
		double tw = open.x - p.x - 28;
		if (res->failed) {
			char line[300];
			snprintf(line, sizeof line, "%s: upload failed; details in grabit.log", res->name);
			ui_draw_text_fit_rgba(cr, p.x + 16, y + 6, p.w - 32, line, 13, CAIRO_FONT_WEIGHT_NORMAL,
								  GUI_C_ERROR, 1);
			continue;
		}
		const char *shown = res->url[0] ? res->url : res->name;
		ui_draw_text_fit_rgba(cr, p.x + 16, y + 6, tw, shown, 13, CAIRO_FONT_WEIGHT_NORMAL,
							  GUI_C_ACCENT, 1);
		if (!res->url[0]) continue;
		icon_button(cr, open, q->hover == UH_RES_OPEN + i, UG_OPEN);
		icon_button(cr, copy, q->hover == UH_RES_COPY + i, UG_COPY);
	}
	char all[48];
	copy_all_label(q, all, sizeof all);
	if (l->copy_all.w > 0) button(cr, l->copy_all, all, UG_NONE, q->hover == UH_COPY_ALL, true, 0);
}

void upq_draw(struct settings_state *st, cairo_t *cr, struct set_row *r, bool focused) {
	struct set_upq *q = st->upq;
	struct upq_layout l;
	upq_layout(cr, st, r, &l);
	upq_draw_zone(st, cr, &l, focused);
	if (l.bar.w > 0) upq_draw_progress(st, cr, &l);
	if (l.res.w > 0) draw_results(st, cr, &l);
	for (size_t i = 0; i < l.shown; i++)
		upq_draw_card(st, cr, &l, i);
	if (l.more.w > 0) {
		char hid[64];
		hidden_label(q, l.shown, hid, sizeof hid);
		ui_draw_text_fit(cr, l.hidden_x, l.more.y + 5, l.more.x - l.hidden_x, hid, 12.5,
						 CAIRO_FONT_WEIGHT_NORMAL, 0.55);
		button(cr, l.more, "Show more", UG_NONE, q->hover == UH_MORE, !upq_busy(q), 0);
		button(cr, l.all, "Show all", UG_NONE, q->hover == UH_ALL, !upq_busy(q), 0);
	}
	bool idle = !upq_busy(q), any = q->n > 0;
	char label[96];
	upq_go_label(q, label, sizeof label);
	button(cr, l.clear, "Clear all", UG_TRASH, q->hover == UH_CLEAR, any && idle, 0);
	button(cr, l.options, "Options", UG_GEAR, q->hover == UH_OPTIONS || q->options_open, true,
		   upq_changes(q));
	button(cr, l.go, label, UG_UPLOAD, q->hover == UH_GO, any && idle, 0);
}

void upq_draw_overlay(struct settings_state *st, cairo_t *cr, struct set_row *r) {
	struct set_upq *q = st->upq;
	struct upq_layout l;
	upq_layout(cr, st, r, &l);
	struct set_rect b, rm;
	if (!upq_popover(st, &l, &b, &rm)) return;
	struct upq_file *f = &q->files[q->pop];
	upq_load_preview(st, f);
	double rad = grabit_ui_radius(GUI_R_PANEL);
	cairo_set_source_rgba(cr, GUI_C_SHADE, 0.35);
	ui_fill_rect(cr, b.x + 1, b.y + 4, b.w, b.h, rad);
	cairo_set_source_rgba(cr, GUI_C_SURFACE, 1.0);
	ui_fill_rect(cr, b.x, b.y, b.w, b.h, rad);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.16);
	ui_stroke_rect(cr, b.x, b.y, b.w, b.h, rad, 1);
	struct set_rect pv = {b.x + 14, b.y + 14, b.w - 28, UPQ_POP_PREVIEW};
	cairo_set_source_rgba(cr, GUI_C_INK, 0.05);
	ui_fill_rect(cr, pv.x, pv.y, pv.w, pv.h, 6);
	if (f->thumb) {
		grid_draw_image(cr, f->thumb, pv.x, pv.y, pv.w, pv.h, 6, false);
	} else {
		cairo_set_source_rgba(cr, GUI_C_TEXT, 0.6);
		upq_file_upload_icon(cr, pv.x + pv.w / 2, pv.y + pv.h / 2 - 10, 64);
		grid_centered(cr, pv.x, pv.y + pv.h / 2 + 44, pv.w, "no preview for this file type", 12,
					  0.5);
	}
	double y = pv.y + pv.h + 12;
	char line[512];
	snprintf(line, sizeof line, "%s%s%s%s", grabit_basename(f->path), f->mime ? " (" : "",
			 f->mime ? f->mime : "", f->mime ? ")" : "");
	ui_draw_text_fit(cr, b.x + 14, y, b.w - 28, line, 12.5, CAIRO_FONT_WEIGHT_BOLD, 0.7);
	char size[32];
	grid_size_text(f->size, size, sizeof size);
	ui_draw_text_fit(cr, b.x + 14, y + 20, b.w - 28, size, 12.5, CAIRO_FONT_WEIGHT_NORMAL, 0.55);
	button(cr, rm, "Remove", UG_TRASH, q->hover == UH_POP_REMOVE, true, 0);
}
