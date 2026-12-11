// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "ui/window.h"
#include "wl/xkb.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static void reveal(struct settings_state *st, const struct set_row *r) {
	struct set_hist_grid *g = st->grid;
	size_t pos = grid_order_pos(g, g->sel);
	if (pos == SET_NONE) return;
	struct set_rect t = grid_tile_rect(g, r, pos);
	ui_scroll_reveal(st->win, &st->body, t.y - g->bar_h - 8, t.h + GRID_CAPTION + g->bar_h + 16);
}

static size_t vertical(const struct set_hist_grid *g, size_t pos, int dir) {
	double y = g->items[pos].y, x = g->items[pos].x, row = -1;
	size_t best = SET_NONE;
	for (size_t k = 0; k < g->n_items; k++) {
		size_t i = dir > 0 ? k : g->n_items - 1 - k;
		double iy = g->items[i].y;
		if (dir > 0 ? iy <= y : iy >= y) continue;
		if (row < 0) row = iy;
		if (iy != row) break;
		if (best == SET_NONE || fabs(g->items[i].x - x) < fabs(g->items[best].x - x)) best = i;
	}
	return best;
}

static size_t next_stop(const struct set_hist_grid *g, size_t at, bool back) {
	size_t order[GF_COUNT + 1], n = 0;
	for (size_t i = 0; i < GF_COUNT; i++)
		if (g->stops[i].w > 0) order[n++] = i;
	order[n++] = SET_NONE;
	size_t k = 0;
	while (k < n && order[k] != at)
		k++;
	if (k == n) k = n - 1;
	if (back) return k == 0 ? (size_t)-2 : order[k - 1];
	return k + 1 >= n ? (size_t)-2 : order[k + 1];
}

bool set_hist_focus_search(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	size_t row;
	grid_relayout(st);
	if (!g || !grid_row(st, &row) || g->bar_h <= 0) return false;
	st->area = AREA_BODY;
	st->focus = row;
	g->focus_stop = GF_SEARCH;
	g->typing = true;
	ui_text_select_all(&g->query);
	st->body.offset = 0;
	ui_window_damage(st->win);
	return true;
}

static bool search_key(struct settings_state *st, const struct set_row *r, xkb_keysym_t sym,
					   uint8_t mods) {
	struct set_hist_grid *g = st->grid;
	if (sym == XKB_KEY_Down || sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab) return false;
	char before[UI_TEXT_MAX];
	snprintf(before, sizeof before, "%s", g->query.buf);
	enum ui_text_result res = ui_text_key(&g->query, sym, mods, false);
	if (res == UI_TEXT_CANCEL) {
		if (g->query.len) {
			ui_text_set(&g->query, "");
		} else {
			g->typing = false;
			g->focus_stop = SET_NONE;
		}
	} else if (res == UI_TEXT_COMMIT) {
		g->typing = false;
		g->focus_stop = SET_NONE;
		if (g->n_items) g->sel = g->items[0].entry;
		reveal(st, r);
	} else if (res == UI_TEXT_IGNORED) {
		return false;
	}
	if (strcmp(before, g->query.buf) != 0) grid_changed(st);
	ui_window_damage(st->win);
	return true;
}

static void set_hist_grid_menu(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	size_t row;
	const struct set_row *r = grid_row(st, &row);
	if (!g || g->n_items == 0 || !r) return;
	size_t pos = grid_order_pos(g, g->sel);
	if (pos == SET_NONE) pos = 0;
	g->sel = g->items[pos].entry;
	struct set_rect t = grid_tile_rect(g, r, pos);
	g->tile_menu = true;
	set_hist_open_menu(st, row, &st->hist.v[g->sel], t.x + t.w / 2, t.y + t.h / 2);
}

bool set_hist_grid_keys(struct settings_state *st, xkb_keysym_t sym, uint8_t mods) {
	struct set_hist_grid *g = st->grid;
	const struct set_row *r = grid_row(st, NULL);
	if (!g || !r) return false;
	grid_relayout(st);
	bool shift = (mods & KB_MOD_SHIFT) != 0, ctrl = (mods & KB_MOD_CTRL) != 0;
	if (g->typing && g->focus_stop == GF_SEARCH && search_key(st, r, sym, mods)) return true;
	uint32_t ch = xkb_keysym_to_utf32(sym);
	bool printable = ch > 0x20 && ch != 0x7f && !(mods & (KB_MOD_ALT | KB_MOD_SUPER));
	if (!g->typing && g->bar_h > 0 && !ctrl && printable) {
		bool had = g->query.len > 0;
		set_hist_focus_search(st);
		ui_text_set(&g->query, "");
		bool done = search_key(st, r, sym, mods);
		if (had) grid_changed(st);
		return done;
	}
	bool back = sym == XKB_KEY_ISO_Left_Tab || (sym == XKB_KEY_Tab && shift);
	if (sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab) {
		size_t to = next_stop(g, g->focus_stop, back);
		if (to == (size_t)-2) return false;
		g->focus_stop = to;
		g->typing = to == GF_SEARCH;
		if (to == SET_NONE && grid_order_pos(g, g->sel) == SET_NONE && g->n_items)
			g->sel = g->items[0].entry;
		ui_window_damage(st->win);
		return true;
	}
	if ((sym == XKB_KEY_Menu || (sym == XKB_KEY_F10 && shift)) && g->focus_stop == SET_NONE) {
		set_hist_grid_menu(st);
		return true;
	}
	if (g->focus_stop != SET_NONE) {
		if (sym == XKB_KEY_Down) {
			g->focus_stop = SET_NONE;
			g->typing = false;
			if (grid_order_pos(g, g->sel) == SET_NONE && g->n_items) g->sel = g->items[0].entry;
			reveal(st, r);
			ui_window_damage(st->win);
			return true;
		}
		if (sym == XKB_KEY_Return || sym == XKB_KEY_space) {
			grid_activate_stop(st, r, g->focus_stop);
			ui_window_damage(st->win);
			return true;
		}
		if (sym == XKB_KEY_Left || sym == XKB_KEY_Right) {
			size_t to = next_stop(g, g->focus_stop, sym == XKB_KEY_Left);
			if (to != (size_t)-2 && to != SET_NONE) g->focus_stop = to;
			g->typing = g->focus_stop == GF_SEARCH;
			ui_window_damage(st->win);
			return true;
		}
		return sym == XKB_KEY_Up;
	}
	if (g->n_items == 0) return false;
	size_t pos = grid_order_pos(g, g->sel);
	if (pos == SET_NONE) pos = 0;
	size_t to = pos;
	switch (sym) {
	case XKB_KEY_Left:
		to = pos ? pos - 1 : pos;
		break;
	case XKB_KEY_Right:
		to = pos + 1 < g->n_items ? pos + 1 : pos;
		break;
	case XKB_KEY_Up:
		to = vertical(g, pos, -1);
		if (to == SET_NONE) {
			if (g->bar_h <= 0) return false;
			g->focus_stop = GF_SEARCH;
			g->typing = true;
			st->body.offset = 0;
			ui_window_damage(st->win);
			return true;
		}
		break;
	case XKB_KEY_Down:
		to = vertical(g, pos, 1);
		if (to == SET_NONE) to = pos;
		break;
	case XKB_KEY_Home:
		to = 0;
		break;
	case XKB_KEY_End:
		to = g->n_items - 1;
		break;
	case XKB_KEY_Return:
	case XKB_KEY_space:
		g->sel = g->items[pos].entry;
		viewer_show(st, g->sel);
		return true;
	default:
		return false;
	}
	g->sel = g->items[to].entry;
	reveal(st, r);
	ui_window_damage(st->win);
	return true;
}
