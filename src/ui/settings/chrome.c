// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/internal.h"

#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/settings/view.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/window.h"
#include "util/util.h"

#include <math.h>

static bool set_search_clear_rect(const struct settings_state *st, struct set_rect *out) {
	if (st->search.len == 0) return false;
	double sw = set_sidebar_w(st->view_w);
	*out = (struct set_rect){sw - SET_PAD - SET_SEARCH_H, SET_PAD - st->side.offset,
							 SET_SEARCH_H, SET_SEARCH_H};
	return true;
}

size_t set_side_hit(const struct settings_state *st, double x, double y) {
	struct set_rect clear;
	if (set_search_clear_rect(st, &clear) && set_rect_contains(&clear, x, y))
		return SET_SIDE_CLEAR;
	double cy = y + st->side.offset;
	if (cy >= SET_PAD && cy < SET_PAD + SET_SEARCH_H) return SET_SIDE_SEARCH;
	for (size_t i = 0; i < st->n_pages; i++) {
		double ry = set_side_row_y(st, i);
		if (cy >= ry && cy < ry + SET_SIDE_ROW_H) return i;
	}
	return SET_NONE;
}

const char *set_tip_text(struct settings_state *st, size_t row, enum set_part part) {
	if (row == SET_SIDE_CLEAR) return "Clear search";
	struct set_page *p = set_current_page(st);
	if (row >= p->n) return NULL;
	const struct set_row *r = p->rows[row];
	switch (part) {
	case SP_RESET: {
		char def[96];
		set_default_text(r, def, sizeof def);
		if (r->info.secret || !def[0])
			snprintf(st->tip_buf, sizeof st->tip_buf, "Reset to default");
		else
			snprintf(st->tip_buf, sizeof st->tip_buf, "Reset to default (%s)", def);
		return st->tip_buf;
	}
	case SP_AUX:
		if (r->aux == AUX_EYE) return r->reveal ? "Hide" : "Show";
		if (r->aux == AUX_RECORD) return "Record keys";
		return NULL;
	case SP_MINUS:
		return set_step_enabled(st, r, -1) ? "Decrease (Shift+click: by 10)" : NULL;
	case SP_PLUS:
		return set_step_enabled(st, r, 1) ? "Increase (Shift+click: by 10)" : NULL;
	case SP_LABEL:
	case SP_NONE:
	case SP_ROW:
	case SP_CONTROL:
	case SP_ALT:
	case SP_ALT2:
		break;
	}
	return NULL;
}

#define LEGEND_ROW 20.0
#define LEGEND_N 4

double set_legend_h(void) {
	return 26 + LEGEND_N * LEGEND_ROW + SET_PAD;
}

#define SIDE_BOTTOM_GAP 20.0

static size_t bottom_pages(const struct settings_state *st) {
	size_t n = 0;
	for (size_t i = 0; i < st->n_pages; i++)
		n += st->pages[i].bottom;
	return n;
}

static double sidebar_list_end(const struct settings_state *st) {
	size_t bot = bottom_pages(st);
	return SET_SIDE_LIST_Y + (double)(st->n_pages - bot) * SET_SIDE_ROW_H +
		   (bot ? SIDE_BOTTOM_GAP + (double)bot * SET_SIDE_ROW_H : 0);
}

double set_legend_y(const struct settings_state *st, double h) {
	double y = h - set_legend_h();
	double min = sidebar_list_end(st) + 16;
	return y < min ? min : y;
}

double set_side_row_y(const struct settings_state *st, size_t i) {
	size_t top = 0, below = 0;
	for (size_t j = 0; j < st->n_pages; j++) {
		if (!st->pages[j].bottom)
			top += j < i;
		else if (j < i)
			below++;
	}
	if (i >= st->n_pages || !st->pages[i].bottom) return SET_SIDE_LIST_Y + (double)top * SET_SIDE_ROW_H;
	double start = set_legend_y(st, st->view_h) - 12 - (double)bottom_pages(st) * SET_SIDE_ROW_H;
	return start + (double)below * SET_SIDE_ROW_H;
}

static void draw_legend(cairo_t *cr, double sw, double y) {
	cairo_set_source_rgba(cr, GUI_C_INK, 0.08);
	cairo_rectangle(cr, SET_PAD, y, sw - SET_PAD * 2, 1);
	cairo_fill(cr);
	ui_draw_text_fit(cr, SET_PAD + 4, y + 8, sw - SET_PAD * 2, "Key", 11, CAIRO_FONT_WEIGHT_BOLD,
					 0.55);
	static const char *const TEXT[LEGEND_N] = {"Changed from default", "Not used right now",
											   "Invalid value", "Config key name"};
	double x = SET_PAD + 4, tx = x + 30, tw = sw - tx - SET_PAD;
	for (int i = 0; i < LEGEND_N; i++) {
		double ry = y + 26 + i * LEGEND_ROW, cy = ry + LEGEND_ROW / 2.0 - 1;
		double alpha = 0.66;
		switch (i) {
		case 0:
			set_draw_chip(cr, x, cy, "Mod", 8.0, true, NULL);
			break;
		case 1:
			ui_draw_text_fit(cr, x, cy - 8, 24, "Aa", 12, CAIRO_FONT_WEIGHT_NORMAL, 0.35);
			alpha = 0.4;
			break;
		case 2:
			ui_warning_icon_draw(cr, x + 10, cy, 11);
			break;
		case 3:
			set_draw_chip(cr, x + 1, cy, "a.b", 8.5, false, NULL);
			break;
		}
		ui_draw_text_fit(cr, tx, cy - 8, tw, TEXT[i], 11.5, CAIRO_FONT_WEIGHT_NORMAL, alpha);
	}
}

void set_draw_selection(cairo_t *cr, double x, double y, double w, double h, bool sel, bool hot,
						double hover_alpha) {
	if (!sel && !hot) return;
	if (sel)
		grabit_ui_accent(cr, hot ? 0.30 : 0.22);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, hover_alpha);
	ui_fill_rect(cr, x, y, w, h, grabit_ui_radius(GUI_R_BTN));
}

void set_draw_sidebar(struct settings_state *st, cairo_t *cr, double sw, double h) {
	cairo_set_source_rgba(cr, GUI_C_INK, 0.03);
	cairo_rectangle(cr, 0, 0, sw, h);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.08);
	cairo_rectangle(cr, sw, 0, 1, h);
	cairo_fill(cr);

	cairo_save(cr);
	cairo_rectangle(cr, 0, 0, sw, h);
	cairo_clip(cr);
	cairo_translate(cr, 0, -st->side.offset);

	bool searching = st->search.len > 0;
	ui_text_draw(cr, st->area == AREA_SEARCH ? &st->search : NULL, SET_PAD, SET_PAD,
				 sw - SET_PAD * 2, SET_SEARCH_H, searching ? SET_SEARCH_H - 6 : 0, false,
				 st->search.buf, "Search  (Ctrl+F)");
	if (searching) {
		cairo_set_source_rgba(cr, GUI_C_INK, st->side_hover == SET_SIDE_CLEAR ? 0.95 : 0.55);
		grabit_cairo_cross(cr, sw - SET_PAD - SET_SEARCH_H / 2.0, SET_PAD + SET_SEARCH_H / 2.0, 4, 1.4);
	}
	draw_legend(cr, sw, set_legend_y(st, h));

	for (size_t i = 0; i < st->n_pages; i++) {
		double y = set_side_row_y(st, i);
		if (st->pages[i].bottom && (i == 0 || !st->pages[i - 1].bottom)) {
			cairo_set_source_rgba(cr, GUI_C_INK, 0.08);
			cairo_rectangle(cr, SET_PAD, y - 8, sw - SET_PAD * 2, 1);
			cairo_fill(cr);
		}
		bool sel = !searching && i == st->page;
		set_draw_selection(cr, SET_PAD / 2.0, y, sw - SET_PAD, SET_SIDE_ROW_H - 2, sel,
						   i == st->side_hover, 0.05);
		if (sel && st->area == AREA_SIDEBAR && st->focus_visible) {
			grabit_ui_accent(cr, 0.9);
			ui_fill_rect(cr, SET_PAD / 2.0, y + 7, 3, SET_SIDE_ROW_H - 16, 1.5);
		}
		double tw = sw - SET_PAD * 2 - 8;
		double alpha = sel ? 1.0 : 0.86;
		if (searching) {
			size_t hits = set_page_matches(st, i);
			if (hits == 0) alpha = 0.3;
			char count[24];
			snprintf(count, sizeof count, "%zu", hits);
			double cw = ui_text_width(cr, count, 11.5, CAIRO_FONT_WEIGHT_NORMAL);
			if (hits)
				ui_draw_text_fit(cr, sw - SET_PAD - 6 - cw, y + 8, cw + 1, count, 11.5,
								 CAIRO_FONT_WEIGHT_NORMAL, 0.55);
			tw -= cw + 10;
		}
		ui_draw_text_fit(cr, SET_PAD + 8, y + 7, tw, st->pages[i].title, 13,
						 CAIRO_FONT_WEIGHT_NORMAL, alpha);
	}
	cairo_restore(cr);
	ui_scroll_draw(cr, &st->side, sw);
}

void set_draw_tip(struct settings_state *st, cairo_t *cr) {
	if (!set_tip_visible(st)) return;
	const char *text = set_tip_text(st, st->tip_row, st->tip_part);
	if (!text) return;
	struct set_rect a;
	if (st->tip_row == SET_SIDE_CLEAR) {
		if (!set_search_clear_rect(st, &a)) return;
	} else {
		struct set_page *p = set_current_page(st);
		if (st->tip_row >= p->n || !set_part_rect(st, p->rows[st->tip_row], st->tip_part, &a))
			return;
		a.x += set_body_x(st);
		a.y -= st->body.offset;
	}
	grabit_ui_tooltip(cr, 1.0, text, a.x + a.w / 2.0, a.y, a.y + a.h, st->view_w);
}

void set_draw_toast(struct settings_state *st, cairo_t *cr, double height) {
	st->toast_btn = (struct set_rect){0};
	if (!st->toast_until) return;
	const char *btn = st->toast_label;
	double size = 12, pad = 10, gap = 14, line = 16;
	double uw = btn ? ui_text_width(cr, btn, size, CAIRO_FONT_WEIGHT_BOLD) : 0;
	double extra = pad * 2 + (btn ? gap + uw : 0);
	double room = set_body_w(st) - SET_BODY_PAD * 2 - extra;
	char lines[3][160];
	size_t n = set_wrap(cr, st->toast, room, size, lines, 3);
	double tw = 0;
	for (size_t i = 0; i < n; i++) {
		double lw = ui_text_width(cr, lines[i], size, CAIRO_FONT_WEIGHT_NORMAL);
		if (lw > tw) tw = lw;
	}
	if (tw > room) tw = room;
	double w = tw + extra, h = 14 + line * (double)(n ? n : 1);
	double x = set_body_x(st) + (set_body_w(st) - w) / 2.0, y = height - 18 - h;
	cairo_set_source_rgba(cr, GUI_C_SHADE, 0.78);
	ui_fill_rect(cr, x, y, w, h, grabit_ui_radius(GUI_R_TIP));
	for (size_t i = 0; i < n; i++)
		ui_draw_text_fit(cr, x + pad, y + 7 + line * (double)i, tw, lines[i], size,
						 CAIRO_FONT_WEIGHT_NORMAL, 1.0);
	if (!btn) return;
	double ux = x + pad + tw + gap, ty = y + (h - line) / 2.0;
	static const double C[2][3] = {{GUI_C_ACCENT}, {GUI_C_ERROR}};
	const double *c = C[st->toast_danger];
	ui_draw_text_fit_rgba(cr, ux, ty, uw + 1, btn, size, CAIRO_FONT_WEIGHT_BOLD, c[0], c[1], c[2],
						  1.0);
	double hit_x = ux - gap / 2;
	st->toast_btn = (struct set_rect){hit_x, y, x + w - hit_x, h};
}

void set_draw_drop_overlay(struct settings_state *st, cairo_t *cr, double w, double h) {
	cairo_set_source_rgba(cr, GUI_C_PANEL, 0.86);
	cairo_rectangle(cr, 0, 0, w, h);
	cairo_fill(cr);
	double pad = 18, r = grabit_ui_radius(GUI_R_PANEL);
	double dash[] = {6, 5};
	cairo_save(cr);
	cairo_set_dash(cr, dash, 2, 0);
	grabit_ui_accent(cr, 0.9);
	cairo_set_line_width(cr, 2);
	grabit_cairo_rect_r(cr, pad, pad, w - pad * 2, h - pad * 2, r);
	cairo_stroke(cr);
	cairo_restore(cr);
	const struct set_drop_hint *hint = set_drop_hint(st);
	const char *title = hint->title;
	const char *sub = hint->sub;
	double tw = ui_text_width(cr, title, 17, CAIRO_FONT_WEIGHT_BOLD);
	double sw = ui_text_width(cr, sub, 12.5, CAIRO_FONT_WEIGHT_NORMAL);
	ui_draw_text_fit(cr, (w - fmin(tw, w - pad * 4)) / 2, h / 2 - 22, w - pad * 4, title, 17, CAIRO_FONT_WEIGHT_BOLD,
					 0.95);
	ui_draw_text_fit(cr, (w - fmin(sw, w - pad * 4)) / 2, h / 2 + 6, w - pad * 4, sub, 12.5,
					 CAIRO_FONT_WEIGHT_NORMAL, 0.6);
}
