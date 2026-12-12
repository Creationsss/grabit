// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "config/config.h"
#include "ui/window.h"
#include "util/util.h"
#include "wl/xkb.h"

#include <linux/input-event-codes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

void grid_changed(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	g->dirty = true;
	g->hover = SET_NONE;
	st->body.offset = 0;
	ui_window_damage(st->win);
}

static void pick_date(struct settings_state *st, const char *label) {
	for (int i = 0; i < GD_COUNT; i++)
		if (strcmp(label, GRID_DATE_LABELS[i]) == 0) st->grid->date = (enum grid_date)i;
	grid_changed(st);
}

static void pick_size(struct settings_state *st, const char *label) {
	for (int i = 0; i < GS_COUNT; i++)
		if (strcmp(label, GRID_SIZE_LABELS[i]) == 0) st->grid->size = (enum grid_size)i;
	grid_changed(st);
}

static void pick_service(struct settings_state *st, const char *label) {
	snprintf(st->grid->service, sizeof st->grid->service, "%s",
			 strcmp(label, "All services") == 0 ? "" : label);
	grid_changed(st);
}

static bool seen_service(const struct settings_state *st, size_t upto, const char *s) {
	for (size_t i = 0; i < upto; i++)
		if (st->hist.v[i].service && strcmp(st->hist.v[i].service, s) == 0) return true;
	return false;
}

static void open_filter(struct settings_state *st, size_t stop, double bx, double by) {
	size_t row;
	if (!grid_row(st, &row)) return;
	set_open_actions(st, row, bx, by, NULL);
	st->grid->tile_menu = false;
	if (stop == GF_DATE) {
		for (int i = 0; i < GD_COUNT; i++)
			set_add_action(st, GRID_DATE_LABELS[i], pick_date);
	} else if (stop == GF_SIZE) {
		for (int i = 0; i < GS_COUNT; i++)
			set_add_action(st, GRID_SIZE_LABELS[i], pick_size);
	} else {
		set_add_action(st, "All services", pick_service);
		size_t k = 0;
		for (size_t i = 0; i < st->hist.n && k + 1 < SET_MAX_ACTIONS; i++) {
			const char *s = st->hist.v[i].service;
			if (!s || seen_service(st, i, s)) continue;
			snprintf(st->grid->svc_labels[k], sizeof st->grid->svc_labels[k], "%s", s);
			set_add_action(st, st->grid->svc_labels[k++], pick_service);
		}
	}
}

static void clear_filters(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	ui_text_set(&g->query, "");
	g->type = GT_ALL;
	g->service[0] = '\0';
	g->date = GD_ANY;
	g->size = GS_ANY;
	grid_changed(st);
}

void grid_activate_stop(struct settings_state *st, const struct set_row *r, size_t stop) {
	struct set_hist_grid *g = st->grid;
	if (stop >= GF_TYPE && stop < GF_SERVICE) {
		g->type = (enum grid_type)(stop - GF_TYPE);
		grid_changed(st);
	} else if (stop == GF_SERVICE || stop == GF_DATE || stop == GF_SIZE) {
		struct set_rect s = g->stops[stop];
		open_filter(st, stop, s.x, grid_bar_top(st, r) + s.y + s.h + 4);
	} else if (stop == GF_CLEAR) {
		clear_filters(st);
		g->focus_stop = GF_SEARCH;
		g->typing = true;
	}
}

static void set_hist_grid_press(struct settings_state *st, size_t row, double bx, double by,
								uint32_t button) {
	struct set_hist_grid *g = st->grid;
	const struct set_row *r = set_current_page(st)->rows[row];
	if (!g) return;
	grid_relayout(st);
	size_t stop = grid_bar_at(st, r, bx, by);
	if (stop != SET_NONE) {
		g->typing = stop == GF_SEARCH;
		if (stop == GF_COUNT) {
			g->focus_stop = SET_NONE;
			return;
		}
		g->focus_stop = stop;
		if (stop == GF_SEARCH) {
			ui_text_click(&g->query, bx - g->stops[GF_SEARCH].x, false,
						  (ui_window_mods(st->win) & KB_MOD_SHIFT) != 0);
			return;
		}
		if (button == BTN_LEFT) grid_activate_stop(st, r, stop);
		return;
	}
	g->typing = false;
	size_t pos = grid_tile_at(st, r, bx, by);
	if (pos == SET_NONE) return;
	size_t i = g->items[pos].entry;
	g->sel = i;
	g->focus_stop = SET_NONE;
	g->hover = SET_NONE;
	g->previewed = false;
	if (button == BTN_RIGHT) {
		g->tile_menu = true;
		set_hist_open_menu(st, row, &st->hist.v[i], bx, by);
	} else {
		viewer_show(st, i);
	}
}

static int set_hist_grid_motion(struct settings_state *st, struct set_row *r, double bx, double by) {
	struct set_hist_grid *g = st->grid;
	if (!g) return 0;
	size_t stop = r && st->popup == POPUP_NONE ? grid_bar_at(st, r, bx, by) : SET_NONE;
	size_t pos = r && st->popup == POPUP_NONE && stop == SET_NONE ? grid_tile_at(st, r, bx, by) : SET_NONE;
	size_t i = pos == SET_NONE ? SET_NONE : g->items[pos].entry;
	size_t bh = stop == GF_COUNT ? SET_NONE : stop;
	if (bh != g->bar_hover) {
		g->bar_hover = bh;
		if (st->win) ui_window_damage(st->win);
	}
	if (i != g->hover) {
		g->hover = i;
		g->hover_at = grabit_now_ms();
		g->previewed = false;
		if (st->win) {
			ui_window_damage(st->win);
			set_arm_timer(st);
		}
	}
	if (stop == GF_SEARCH) return 2;
	return i != SET_NONE || bh != SET_NONE ? 1 : 0;
}

void set_hist_grid_key(struct settings_state *st, struct set_row *r) {
	(void)r;
	struct set_hist_grid *g = st->grid;
	if (!g || g->n_items == 0) return;
	if (grid_order_pos(g, g->sel) == SET_NONE) g->sel = g->items[0].entry;
	viewer_show(st, g->sel);
}

static double custom_height(struct settings_state *st, struct set_row *r) {
	(void)r;
	return set_hist_grid_h(st);
}

static void custom_draw(struct settings_state *st, cairo_t *cr, struct set_row *r, bool active) {
	set_hist_grid_draw(st, cr, r, active && st->focus_visible);
}

static void custom_press(struct settings_state *st, struct set_row *r, double bx, double by,
						 uint32_t button) {
	struct set_page *p = set_current_page(st);
	for (size_t i = 0; i < p->n; i++)
		if (p->rows[i] == r) set_hist_grid_press(st, i, bx, by, button);
}

static bool custom_key(struct settings_state *st, struct set_row *r, xkb_keysym_t sym,
					   uint8_t mods) {
	(void)r;
	return set_hist_grid_keys(st, sym, mods);
}

static void custom_overlay(struct settings_state *st, cairo_t *cr, struct set_row *r) {
	(void)r;
	set_hist_overlay_draw(st, cr);
}

const struct set_custom SET_GRID_CUSTOM = {
	.height = custom_height,
	.draw = custom_draw,
	.press = custom_press,
	.motion = set_hist_grid_motion,
	.key = custom_key,
	.typing = set_hist_typing,
	.overlay = custom_overlay,
};
