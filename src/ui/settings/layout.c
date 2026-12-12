// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/layout.h"

#include "ui/widgets.h"
#include "ui/window.h"

#include <string.h>

double set_sidebar_w(double window_w) {
	double want = window_w * 0.26;
	if (want < SET_SIDEBAR_MIN) want = SET_SIDEBAR_MIN;
	if (want > SET_SIDEBAR_MAX) want = SET_SIDEBAR_MAX;
	return want;
}

double set_ui_scale(const struct settings_state *st) {
	return st->win && st->win->scale120 > 0 ? st->win->scale120 / 120.0 : 1.0;
}

double set_body_x(const struct settings_state *st) {
	return set_sidebar_w(st->view_w) + 1;
}

double set_body_w(const struct settings_state *st) {
	return st->view_w - set_body_x(st);
}

void set_layout(struct settings_state *st) {
	cairo_t *cr = ui_measure_cr();
	struct set_page *p = set_current_page(st);
	double y = rows_top(st);
	char lines[SET_HINT_MAX_LINES][160];
	const char *section = NULL;
	for (size_t i = 0; i < p->n; i++) {
		struct set_row *r = p->rows[i];
		double tw = row_text_w(st, r);
		r->section_head = p != &st->results && r->section &&
						  (!section || strcmp(r->section, section) != 0);
		section = r->section;
		if (r->section_head) y += SET_SECTION_H;
		if (r->custom) {
			r->y = y;
			r->h = r->custom->height(st, r);
			y += r->h;
			continue;
		}
		size_t n = set_wrap(cr, r->note, tw, SET_HINT_SIZE, lines, 2) +
				   set_wrap(cr, set_inactive_reason(st, r), tw, SET_HINT_SIZE, lines, 2) +
				   set_wrap(cr, row_hint(st, r), tw, SET_HINT_SIZE, lines, SET_HINT_MAX_LINES);
		if (r->error[0]) n += set_wrap(cr, r->error, error_w(st), SET_HINT_SIZE, lines, 3);
		double h = SET_ROW_PAD * 2 + LABEL_LINE + KEY_LINE + (double)n * SET_HINT_LINE +
				   (r->error[0] ? 4 : 0);
		double min = SET_ROW_PAD * 2 + SET_CTRL_H;
		r->y = y;
		r->h = h < min ? min : h;
		y += r->h;
	}
}

double set_content_h(struct settings_state *st) {
	struct set_page *p = set_current_page(st);
	if (p->n == 0) return rows_top(st) + 40;
	const struct set_row *last = p->rows[p->n - 1];
	return last->y + last->h + SET_BODY_PAD;
}

bool set_part_rect(struct settings_state *st, const struct set_row *r, enum set_part part,
				   struct set_rect *out) {
	double cx = ctrl_x(st), cw = ctrl_w(st);
	double y = r->y + SET_ROW_PAD;
	double right = set_body_w(st) - SET_BODY_PAD;
	switch (part) {
	case SP_NONE:
		return false;
	case SP_RESET: {
		if (!set_can_reset(st, r)) return false;
		double x0 = r->info.kind == CFG_KIND_BOOL ? right - UI_TOGGLE_W : cx;
		*out = (struct set_rect){x0 - 6 - SET_RESET_W, y + (SET_CTRL_H - SET_RESET_W) / 2.0,
								 SET_RESET_W, SET_RESET_W};
		return true;
	}
	case SP_ROW:
		*out = (struct set_rect){0, r->y, set_body_w(st), r->h};
		return true;
	case SP_LABEL: {
		double lw = ui_text_width(ui_measure_cr(), r->label, SET_LABEL_SIZE,
								  CAIRO_FONT_WEIGHT_NORMAL);
		double tw = row_text_w(st, r);
		*out = (struct set_rect){SET_BODY_PAD, label_y(r), lw < tw ? lw : tw, LABEL_LINE};
		return true;
	}
	case SP_MINUS:
		if (r->info.kind != CFG_KIND_INT) return false;
		*out = (struct set_rect){cx, y, SET_BTN_W, SET_CTRL_H};
		return true;
	case SP_PLUS:
		if (r->info.kind != CFG_KIND_INT) return false;
		*out = (struct set_rect){cx + cw - SET_BTN_W, y, SET_BTN_W, SET_CTRL_H};
		return true;
	case SP_AUX:
		if (r->aux == AUX_NONE) return false;
		*out = (struct set_rect){cx + cw - SET_BTN_W, y, SET_BTN_W, SET_CTRL_H};
		return true;
	case SP_ALT:
	case SP_ALT2: {
		size_t k = (size_t)(part - SP_ALT);
		if (!r->alt[k].label) return false;
		*out = (struct set_rect){right - (double)(k + 2) * SET_ROW_BTN_W - (double)(k + 1) * 2 * SET_GAP,
								 y, SET_ROW_BTN_W, SET_CTRL_H};
		return true;
	}
	case SP_CONTROL:
		if (r->button) {
			*out = (struct set_rect){right - SET_ROW_BTN_W, y, SET_ROW_BTN_W, SET_CTRL_H};
			return true;
		}
		switch (r->info.kind) {
		case CFG_KIND_BOOL:
			*out = (struct set_rect){right - UI_TOGGLE_W, y + (SET_CTRL_H - UI_TOGGLE_H) / 2.0,
									 UI_TOGGLE_W, UI_TOGGLE_H};
			return true;
		case CFG_KIND_INT:
			*out = (struct set_rect){cx + SET_BTN_W + SET_GAP, y,
									 cw - 2 * (SET_BTN_W + SET_GAP), SET_CTRL_H};
			return true;
		case CFG_KIND_ENUM:
		case CFG_KIND_TEXT:
		case CFG_KIND_KEYBIND:
			*out = (struct set_rect){cx, y, cw - (r->aux ? SET_BTN_W + SET_GAP : 0),
									 SET_CTRL_H};
			return true;
		}
	}
	return false;
}

bool set_rect_contains(const struct set_rect *r, double x, double y) {
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

size_t set_row_at(struct settings_state *st, double y) {
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; i < p->n; i++)
		if (y >= p->rows[i]->y && y < p->rows[i]->y + p->rows[i]->h) return i;
	return SET_NONE;
}

enum set_part set_part_at(struct settings_state *st, const struct set_row *r, double x,
						  double y) {
	static const enum set_part ORDER[] = {SP_RESET, SP_MINUS, SP_PLUS, SP_AUX,
										  SP_ALT2, SP_ALT, SP_CONTROL, SP_LABEL};
	if (r->custom) return SP_ROW;
	struct set_rect rc;
	for (size_t i = 0; i < sizeof ORDER / sizeof *ORDER; i++)
		if (set_part_rect(st, r, ORDER[i], &rc) && set_rect_contains(&rc, x, y)) return ORDER[i];
	return SP_ROW;
}
