// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/layout.h"

#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/settings/events.h"
#include "ui/settings/hist.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/window.h"
#include "util/util.h"

#include <string.h>

#define KEY_SIZE 10.5
#define CHIP_R 4.0
#define TAG_SIZE 9.5
#define CHIP_PAD 5.0

size_t set_wrap(cairo_t *cr, const char *text, double max_w, double size,
				char lines[][160], size_t max_lines) {
	if (!text || !*text) return 0;
	char src[UI_TEXT_MAX];
	size_t len = strlen(text);
	len = grabit_utf8_valid_prefix(text, len < sizeof src ? len : sizeof src - 1);
	memcpy(src, text, len);
	src[len] = '\0';
	ui_set_font(cr, size, CAIRO_FONT_WEIGHT_NORMAL);
	size_t n = 0;
	const char *p = src;
	while (*p && n < max_lines) {
		while (*p == ' ')
			p++;
		size_t best = 0;
		size_t i = 0;
		char buf[160];
		while (p[i] && i < sizeof buf - 4) {
			size_t j = i;
			while (p[j] && p[j] != ' ' && j < sizeof buf - 4)
				j++;
			j = grabit_utf8_valid_prefix(p, j);
			if (j == i) break;
			memcpy(buf, p, j);
			buf[j] = '\0';
			cairo_text_extents_t ext;
			cairo_text_extents(cr, buf, &ext);
			if (ext.x_advance > max_w && best > 0) break;
			best = j;
			if (ext.x_advance > max_w) break;
			i = j;
			if (p[i] == ' ') i++;
		}
		if (best == 0)
			best = grabit_utf8_valid_prefix(p, strlen(p) < sizeof buf - 4 ? strlen(p)
																		  : sizeof buf - 4);
		if (best == 0) break;
		bool last = n + 1 == max_lines && p[best];
		memcpy(lines[n], p, best);
		lines[n][best] = '\0';
		if (last) memcpy(lines[n] + grabit_utf8_prev(lines[n], best), "\xe2\x80\xa6", 4);
		n++;
		p += best;
	}
	return n;
}

double set_draw_chip(cairo_t *cr, double x, double cy, const char *text, double size,
					 bool accent, double *base) {
	(accent ? ui_set_font : ui_set_mono_font)(cr, size, CAIRO_FONT_WEIGHT_NORMAL);
	cairo_font_extents_t fe;
	cairo_font_extents(cr, &fe);
	cairo_text_extents_t te, cap;
	cairo_text_extents(cr, text, &te);
	cairo_text_extents(cr, "H", &cap);
	double h = fe.ascent + fe.descent + 3, w = te.x_advance + CHIP_PAD * 2;
	double y = ui_snap_y(cr, cy - cap.y_bearing / 2);
	if (base) *base = y;
	if (accent)
		grabit_ui_accent(cr, 0.16);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, 0.08);
	ui_fill_rect(cr, x, cy - h / 2, w, h, CHIP_R);
	if (accent)
		grabit_ui_accent(cr, 0.95);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, 0.78);
	cairo_move_to(cr, x + CHIP_PAD, y);
	cairo_show_text(cr, text);
	return w;
}

static void draw_key(cairo_t *cr, double x, double y, double max_w, const char *key,
					 char *tag, const char *meta) {
	double cy = y + KEY_LINE / 2.0, base;
	cairo_save(cr);
	cairo_rectangle(cr, x, y, max_w, KEY_LINE);
	cairo_clip(cr);
	double used = set_draw_chip(cr, x, cy, key, KEY_SIZE, false, &base) + 6;
	if (tag[0] && used + 40 < max_w) {
		ui_text_ellipsize(cr, tag, TAG_SIZE, CAIRO_FONT_WEIGHT_NORMAL,
						  max_w - used - CHIP_PAD * 2);
		used += set_draw_chip(cr, x + used, cy, tag, TAG_SIZE, true, NULL) + 8;
	}
	cairo_restore(cr);
	if (!meta || !meta[0] || used + 8 >= max_w) return;
	ui_set_font(cr, SET_HINT_SIZE, CAIRO_FONT_WEIGHT_NORMAL);
	cairo_font_extents_t fe;
	cairo_font_extents(cr, &fe);
	ui_draw_text_fit(cr, x + used, base - fe.ascent, max_w - used, meta, SET_HINT_SIZE,
					 CAIRO_FONT_WEIGHT_NORMAL, 0.5);
}

static void modified_tag(struct settings_state *st, const struct set_row *r, char *out,
						 size_t n) {
	out[0] = '\0';
	if (r->scratch) {
		if (r->once && r->once_value) snprintf(out, n, "This upload");
		return;
	}
	char from[128];
	if (set_override_file(st, r, from, sizeof from)) {
		snprintf(out, n, "From %s", from);
		return;
	}
	if (!set_can_reset(st, r)) return;
	char def[96] = "";
	bool has_def = r->info.kind == CFG_KIND_BOOL || (r->info.def && r->info.def[0]);
	if (!r->info.secret && has_def) set_default_text(r, def, sizeof def);
	if (def[0])
		snprintf(out, n, "Modified \xc2\xb7 default %s", def);
	else
		snprintf(out, n, "Modified");
}

static double draw_wrapped(cairo_t *cr, double x, double y, double w, const char *text,
						   size_t max, double r, double g, double b, double a) {
	char lines[SET_HINT_MAX_LINES][160];
	size_t n = set_wrap(cr, text, w, SET_HINT_SIZE, lines, max);
	for (size_t k = 0; k < n; k++, y += SET_HINT_LINE)
		ui_draw_text_fit_rgba(cr, x, y, w + 4, lines[k], SET_HINT_SIZE, CAIRO_FONT_WEIGHT_NORMAL,
							  r, g, b, a);
	return y;
}

static void draw_row(struct settings_state *st, cairo_t *cr, size_t i, struct set_row *r,
					 bool last) {
	bool active = st->area == AREA_BODY && st->focus == i;
	bool focused = active && st->focus_visible;
	const char *why = set_inactive_reason(st, r);
	double w = set_body_w(st);
	if (r->section_head)
		ui_draw_text_fit(cr, SET_BODY_PAD, r->y - SET_SECTION_H + 12, w - SET_BODY_PAD * 2,
						 r->section, 12, CAIRO_FONT_WEIGHT_BOLD, 0.6);
	if (r->custom) {
		r->custom->draw(st, cr, r, active);
		return;
	}
	set_draw_selection(cr, 8, r->y + 2, w - 16, r->h - 4, false, focused, 0.035);
	if (!last) {
		cairo_set_source_rgba(cr, GUI_C_INK, 0.06);
		cairo_rectangle(cr, SET_BODY_PAD, r->y + r->h - 1, w - SET_BODY_PAD * 2, 1);
		cairo_fill(cr);
	}

	double tw = row_text_w(st, r);
	double ty = label_y(r);
	ui_draw_text_fit(cr, SET_BODY_PAD, ty, tw, r->label, SET_LABEL_SIZE,
					 CAIRO_FONT_WEIGHT_NORMAL, why ? 0.5 : 0.95);

	char tag[192];
	modified_tag(st, r, tag, sizeof tag);
	draw_key(cr, SET_BODY_PAD, ty + LABEL_LINE, tw, r->once ? r->once : r->key, tag,
			 set_current_page(st) == &st->results ? r->page : NULL);

	double y = ty + LABEL_LINE + KEY_LINE + 1;
	y = draw_wrapped(cr, SET_BODY_PAD, y, tw, r->note, 2, GUI_C_ACCENT, 0.95);
	y = draw_wrapped(cr, SET_BODY_PAD, y, tw, why, 2, GUI_C_INK, 0.72);
	y = draw_wrapped(cr, SET_BODY_PAD, y, tw, row_hint(st, r), SET_HINT_MAX_LINES, GUI_C_INK,
					 why ? 0.36 : 0.48);
	if (r->error[0]) {
		y += 4;
		ui_warning_icon_draw(cr, SET_BODY_PAD + 6, y + SET_HINT_LINE / 2.0, 11);
		draw_wrapped(cr, SET_BODY_PAD + ERROR_ICON_W, y, error_w(st), r->error, 3, GUI_C_ERROR,
					 0.95);
	}

	if (why) cairo_push_group(cr);
	set_draw_controls(st, cr, i, r, active, focused);
	if (why) {
		cairo_pop_group_to_source(cr);
		cairo_paint_with_alpha(cr, 0.4);
	}
	set_draw_reset(st, cr, i, r, active);
}

static void draw_body(struct settings_state *st, cairo_t *cr) {
	struct set_page *p = set_current_page(st);
	double bw = set_body_w(st);
	cairo_save(cr);
	cairo_translate(cr, set_body_x(st), 0);
	cairo_rectangle(cr, 0, 0, bw, st->view_h);
	cairo_clip(cr);
	cairo_save(cr);
	cairo_translate(cr, 0, -st->body.offset);

	if (st->banner[0]) {
		cairo_set_source_rgba(cr, GUI_C_ERROR, 0.14);
		grabit_cairo_rect_r(cr, SET_BODY_PAD - 8, SET_TITLE_Y - 6, bw - SET_BODY_PAD * 2 + 16,
							BANNER_H - 6, grabit_ui_radius(GUI_R_BTN));
		cairo_fill(cr);
		ui_draw_text_fit(cr, SET_BODY_PAD, SET_TITLE_Y, bw - SET_BODY_PAD * 2, st->banner,
						 12.5, CAIRO_FONT_WEIGHT_NORMAL, 0.9);
	}
	double y = title_y(st);
	char title[UI_TEXT_MAX + 64];
	if (p == &st->results)
		snprintf(title, sizeof title, "%zu result%s for \xe2\x80\x9c%s\xe2\x80\x9d", p->n,
				 p->n == 1 ? "" : "s", st->search.buf);
	else
		snprintf(title, sizeof title, "%s", p->title);
	double title_w = bw - SET_BODY_PAD * 2;
	st->page_reset_btn = (struct set_rect){0};
	if (p != &st->results && set_page_resettable(st, p)) {
		const char *label = "Reset page";
		double rw = ui_text_width(cr, label, 12, CAIRO_FONT_WEIGHT_NORMAL) + 22, rh = 24;
		double rx = bw - SET_BODY_PAD - rw, ry = y - 3;
		ui_button_draw(cr, rx, ry, rw, rh, label, st->page_reset_hover, false);
		st->page_reset_btn = (struct set_rect){set_body_x(st) + rx, ry - st->body.offset, rw, rh};
		title_w -= rw + 12;
	}
	ui_draw_text_fit(cr, SET_BODY_PAD, y, title_w, title, 17, CAIRO_FONT_WEIGHT_BOLD, 0.92);
	if (p->note)
		ui_draw_text_fit(cr, SET_BODY_PAD, y + TITLE_H, bw - SET_BODY_PAD * 2, p->note, 11.5,
						 CAIRO_FONT_WEIGHT_NORMAL, 0.45);

	double top = st->body.offset, bottom = top + st->view_h;
	for (size_t i = 0; i < p->n; i++) {
		struct set_row *r = p->rows[i];
		if (r->y + r->h < top || r->y - SET_SECTION_H > bottom) continue;
		draw_row(st, cr, i, r, i + 1 == p->n);
	}
	if (p->n == 0 && p == &st->results)
		ui_draw_text_fit(cr, SET_BODY_PAD, rows_top(st), bw - SET_BODY_PAD * 2,
						 "no settings match", 13, CAIRO_FONT_WEIGHT_NORMAL, 0.5);
	for (size_t i = 0; i < p->n; i++)
		if (p->rows[i]->custom && p->rows[i]->custom->overlay) p->rows[i]->custom->overlay(st, cr, p->rows[i]);
	if (!set_hist_view_shown(st)) set_draw_popup(st, cr);
	cairo_restore(cr);
	ui_scroll_draw(cr, &st->body, bw);
	cairo_restore(cr);
}

void set_draw(struct ui_window *w, cairo_t *cr, double width, double height) {
	struct settings_state *st = w->user;
	st->view_w = width;
	st->view_h = height;
	set_layout(st);
	ui_scroll_set(&st->body, set_content_h(st), height);
	double sw = set_sidebar_w(width);
	ui_scroll_set(&st->side, set_legend_y(st, height) + set_legend_h(), height);
	set_draw_sidebar(st, cr, sw, height);
	draw_body(st, cr);
	set_hist_view_draw(st, cr, width, height);
	if (set_hist_view_shown(st) && st->popup != POPUP_NONE) {
		cairo_save(cr);
		cairo_translate(cr, set_body_x(st), -st->body.offset);
		set_draw_popup(st, cr);
		cairo_restore(cr);
	}
	set_draw_toast(st, cr, height);
	set_draw_tip(st, cr);
	set_dialog_draw(st, cr, width, height);
	if (st->drag_over) set_draw_drop_overlay(st, cr, width, height);
}
