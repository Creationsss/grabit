// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/internal.h"

#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/settings/view.h"
#include "ui/theme.h"
#include "ui/widgets.h"

static const char *const MENU_LABELS[MENU_COUNT] = {
	[MENU_RESET] = "Reset to default",
	[MENU_COPY_KEY] = "Copy key name",
};

static struct set_row *popup_row(struct settings_state *st) {
	struct set_page *p = set_current_page(st);
	return st->popup != POPUP_NONE && st->popup_row < p->n ? p->rows[st->popup_row] : NULL;
}

bool set_popup_filtered(struct settings_state *st) {
	struct set_row *r = st->popup == POPUP_SELECT ? popup_row(st) : NULL;
	return r && set_dd_count(r) > SET_POPUP_MAX_ITEMS;
}

static double filter_h(struct settings_state *st) {
	return set_popup_filtered(st) ? SET_POPUP_FILTER_H : 0;
}

size_t set_popup_choice(const struct settings_state *st, size_t i) {
	if (st->popup != POPUP_SELECT) return i;
	return i < st->popup_map_n ? st->popup_map[i] : SET_NONE;
}

size_t set_popup_count(struct settings_state *st) {
	struct set_row *r = popup_row(st);
	if (!r) return 0;
	if (st->popup == POPUP_ACTIONS) return st->popup_act_n;
	return st->popup == POPUP_MENU ? MENU_COUNT : st->popup_map_n;
}

static const char *set_popup_label(struct settings_state *st, size_t i) {
	if (st->popup == POPUP_MENU) return MENU_LABELS[i];
	if (st->popup == POPUP_ACTIONS) return st->popup_acts[i].label;
	return set_dd_label(popup_row(st), set_popup_choice(st, i));
}

bool set_popup_enabled(struct settings_state *st, size_t i) {
	if (st->popup != POPUP_MENU || i != MENU_RESET) return true;
	return set_can_reset(st, popup_row(st));
}

static double popup_h(size_t vis, double filter) {
	return (double)vis * SET_POPUP_ITEM_H + 8 + filter;
}

bool set_popup_rect(struct settings_state *st, struct set_rect *out, size_t *visible) {
	struct set_row *r = popup_row(st);
	if (!r) return false;
	size_t n = set_popup_count(st);
	double fh = filter_h(st);
	size_t vis = fh > 0 || n > SET_POPUP_MAX_ITEMS ? SET_POPUP_MAX_ITEMS : n;
	double h = popup_h(vis, fh);
	double top = st->body.offset, bottom = top + st->view_h;
	if (st->popup == POPUP_MENU || st->popup == POPUP_ACTIONS) {
		if (visible) *visible = vis;
		double x = st->popup_x, y = st->popup_y;
		double max_x = set_body_w(st) - SET_PAD - SET_MENU_W;
		if (x > max_x) x = max_x;
		if (x < SET_PAD) x = SET_PAD;
		if (y + h > bottom) y -= h;
		if (y < top) y = top;
		*out = (struct set_rect){x, y, SET_MENU_W, h};
		return true;
	}
	struct set_rect c;
	if (!set_part_rect(st, r, SP_CONTROL, &c)) return false;
	double below = bottom - (c.y + c.h + 4), above = c.y - 4 - top;
	bool down = h <= below || (h > above && below >= above);
	double room = down ? below : above;
	if (h > room) {
		double fit = (room - 8 - fh) / SET_POPUP_ITEM_H;
		vis = fit < 1 ? 1 : (size_t)fit;
		h = popup_h(vis, fh);
	}
	if (visible) *visible = vis;
	double y = down ? c.y + c.h + 4 : c.y - 4 - h;
	*out = (struct set_rect){c.x, y, c.w, h};
	return true;
}

static bool set_popup_area(struct settings_state *st, struct set_rect *outer,
						   struct set_rect *list) {
	size_t vis;
	if (!set_popup_rect(st, outer, &vis)) return false;
	*list = (struct set_rect){outer->x, outer->y + 4 + filter_h(st), outer->w,
							  (double)vis * SET_POPUP_ITEM_H};
	return true;
}

bool set_popup_sync(struct settings_state *st, struct set_rect *outer, struct set_rect *list) {
	if (!set_popup_area(st, outer, list)) return false;
	ui_scroll_set(&st->popup_scroll, (double)set_popup_count(st) * SET_POPUP_ITEM_H, list->h);
	return true;
}

size_t set_popup_item_at(struct settings_state *st, double bx, double by) {
	struct set_rect d, list;
	if (!set_popup_area(st, &d, &list) || !set_rect_contains(&d, bx, by)) return SET_NONE;
	if (!set_rect_contains(&list, bx, by)) return SET_POPUP_PAD_HIT;
	double rel = by - list.y + st->popup_scroll.offset;
	size_t i = (size_t)(rel / SET_POPUP_ITEM_H);
	return i < set_popup_count(st) ? i : SET_POPUP_PAD_HIT;
}

void set_draw_popup(struct settings_state *st, cairo_t *cr) {
	struct set_rect d;
	size_t vis;
	if (!set_popup_rect(st, &d, &vis)) return;
	double rad = grabit_ui_radius(GUI_R_BTN);
	cairo_set_source_rgba(cr, GUI_C_SHADE, 0.35);
	ui_fill_rect(cr, d.x + 1, d.y + 3, d.w, d.h, rad);
	cairo_set_source_rgba(cr, GUI_C_SURFACE, 1.0);
	ui_fill_rect(cr, d.x, d.y, d.w, d.h, rad);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.14);
	ui_stroke_rect(cr, d.x, d.y, d.w, d.h, rad, 1.0);

	bool select = st->popup == POPUP_SELECT;
	struct set_row *r = popup_row(st);
	size_t n = set_popup_count(st);
	struct set_rect list;
	set_popup_sync(st, &d, &list);
	size_t first = (size_t)(st->popup_scroll.offset / SET_POPUP_ITEM_H);
	size_t cur = select ? set_dd_index_of(st, r) : SET_NONE;
	bool icons = select && set_row_has_icons(r);
	double fh = filter_h(st);
	double text_x = icons ? 18 + SET_ICON_PX : 12;
	if (fh > 0)
		ui_text_draw(cr, &st->popup_filter, d.x + 6, d.y + 6, d.w - 12, fh - 8, 0, false, NULL,
					 icons ? "Search icons" : "Search");
	cairo_save(cr);
	cairo_rectangle(cr, list.x, list.y, list.w, list.h);
	cairo_clip(cr);
	for (size_t idx = first; idx < n && idx <= first + vis; idx++) {
		size_t choice = set_popup_choice(st, idx);
		double y = list.y + (double)idx * SET_POPUP_ITEM_H - st->popup_scroll.offset;
		bool enabled = set_popup_enabled(st, idx);
		bool hot = idx == st->popup_hover && enabled;
		bool is_cur = select && choice == cur;
		set_draw_selection(cr, d.x + 4, y, d.w - 8, SET_POPUP_ITEM_H, is_cur, hot, 0.09);
		if (icons) set_draw_icon(st, cr, set_dd_value(r, choice), d.x + 12, y + SET_POPUP_ITEM_H / 2.0);
		bool dim = !enabled || (select && !set_dd_value(r, choice)[0]);
		double alpha = !enabled ? 0.35 : is_cur ? 1.0
									 : dim		? 0.55
												: 0.86;
		ui_draw_text_fit(cr, d.x + text_x, y + (SET_POPUP_ITEM_H - 16) / 2.0,
						 d.w - text_x - 8, set_popup_label(st, idx), 13,
						 CAIRO_FONT_WEIGHT_NORMAL, alpha);
	}
	if (n == 0)
		ui_draw_text_fit(cr, d.x + 12, list.y + (SET_POPUP_ITEM_H - 16) / 2.0, d.w - 20,
						 icons && ui_icon_is_file(st->popup_filter.buf) &&
								 ui_icon_supported(st->popup_filter.buf)
							 ? "press Enter to use this image file"
							 : "no matches",
						 13, CAIRO_FONT_WEIGHT_NORMAL, 0.5);
	cairo_restore(cr);
	if (n > vis) {
		cairo_save(cr);
		cairo_translate(cr, list.x, list.y);
		ui_scroll_draw(cr, &st->popup_scroll, list.w - 2);
		cairo_restore(cr);
	}
}
