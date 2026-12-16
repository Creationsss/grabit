// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "ui/window.h"
#include "util/util.h"
#include "wl/cursor.h"
#include "wl/xkb.h"

#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define VIEW_OPEN_GRACE_MS 500

static size_t view_hit(const struct set_hist_grid *g, double x, double y) {
	for (size_t i = 0; i < g->n_acts; i++)
		if (set_rect_contains(&g->btn[i], x, y)) return i;
	if (set_rect_contains(&g->close, x, y)) return VIEW_CLOSE;
	if (set_rect_contains(&g->prev, x, y)) return VIEW_PREV;
	if (set_rect_contains(&g->next, x, y)) return VIEW_NEXT;
	if (g->player && g->frame && set_rect_contains(&g->img, x, y)) return VIEW_MEDIA;
	if (set_rect_contains(&g->panel, x, y)) return VIEW_PANEL;
	return SET_NONE;
}

static void step(struct settings_state *st, int dir) {
	struct set_hist_grid *g = st->grid;
	size_t focus = g->view_focus, to = viewer_neighbour(st, dir);
	if (to == SET_NONE) return;
	viewer_show(st, to);
	g->view_focus = focus >= SET_MAX_ACTIONS ? focus : SET_NONE;
}

static void run(struct settings_state *st, size_t i) {
	struct set_hist_grid *g = st->grid;
	if (i == VIEW_CLOSE) {
		viewer_close(st);
		return;
	}
	if (i == VIEW_PREV || i == VIEW_NEXT) {
		step(st, i == VIEW_PREV ? -1 : 1);
		return;
	}
	if (i == VIEW_MEDIA) {
		player_toggle(g->player);
		set_arm_timer(st);
		return;
	}
	if (i >= g->n_acts) return;
	set_toast_action fn = g->acts[i].fn;
	g->view_ran = i;
	char *id = strdup(g->view_id);
	if (id && fn) fn(st, id);
	free(id);
}

bool set_hist_view_anchor(struct settings_state *st, size_t items, size_t *row, double *bx,
						  double *by) {
	struct set_hist_grid *g = st->grid;
	if (!g || g->view_ran >= g->n_acts || !grid_row(st, row)) return false;
	struct set_rect b = g->btn[g->view_ran];
	double h = (double)items * SET_POPUP_ITEM_H + 8;
	bool down = b.y + b.h + 4 + h <= g->panel.y + g->panel.h;
	*bx = b.x - set_body_x(st);
	*by = (down ? b.y + b.h + 4 : b.y - 4 - h) + st->body.offset;
	return true;
}

bool set_hist_view_press(struct settings_state *st, double x, double y, uint32_t button,
						 bool pressed) {
	if (!set_hist_view_shown(st)) return false;
	struct set_hist_grid *g = st->grid;
	size_t hit = view_hit(g, x, y);
	if (hit == VIEW_PANEL) hit = SET_NONE;
	if (pressed) {
		g->view_press = button == BTN_LEFT ? hit : SET_NONE;
		g->view_tip_at = 0;
		if (st->win) ui_window_damage(st->win);
		return true;
	}
	size_t was = g->view_press;
	g->view_press = SET_NONE;
	if (st->win) ui_window_damage(st->win);
	if (hit == VIEW_MEDIA && grabit_now_ms() - g->view_shown_at < VIEW_OPEN_GRACE_MS) return true;
	if (hit == was && hit != SET_NONE) run(st, hit);
	return true;
}

bool set_hist_view_motion(struct settings_state *st, double x, double y) {
	if (!set_hist_view_shown(st)) return false;
	struct set_hist_grid *g = st->grid;
	size_t hit = view_hit(g, x, y);
	if (hit == VIEW_PANEL) hit = SET_NONE;
	st->win->content_cursor = hit == SET_NONE ? GCUR_DEFAULT : GCUR_HAND;
	if (hit != g->view_hover) {
		g->view_hover = hit;
		bool icon = hit == VIEW_PREV || hit == VIEW_NEXT || hit == VIEW_CLOSE;
		g->view_tip_at = icon ? grabit_now_ms() + SET_TIP_DELAY_MS : 0;
		g->tip_drawn = false;
		ui_window_damage(st->win);
		set_arm_timer(st);
	}
	return true;
}

static void tab(struct settings_state *st, bool back) {
	struct set_hist_grid *g = st->grid;
	size_t stops[SET_MAX_ACTIONS + 3], n = 0, at;
	for (size_t i = 0; i < g->n_acts; i++)
		stops[n++] = i;
	if (viewer_neighbour(st, -1) != SET_NONE) stops[n++] = VIEW_PREV;
	if (viewer_neighbour(st, 1) != SET_NONE) stops[n++] = VIEW_NEXT;
	stops[n++] = VIEW_CLOSE;
	for (at = 0; at < n && stops[at] != g->view_focus; at++)
		;
	if (at == n)
		at = back ? n - 1 : 0;
	else
		at = (at + (back ? n - 1 : 1)) % n;
	g->view_focus = stops[at];
}

bool set_hist_view_key(struct settings_state *st, xkb_keysym_t sym) {
	if (!set_hist_view_shown(st)) return false;
	struct set_hist_grid *g = st->grid;
	switch (sym) {
	case XKB_KEY_Escape:
		viewer_close(st);
		break;
	case XKB_KEY_Left:
		step(st, -1);
		break;
	case XKB_KEY_Right:
		step(st, 1);
		break;
	case XKB_KEY_Tab:
		tab(st, (ui_window_mods(st->win) & KB_MOD_SHIFT) != 0);
		break;
	case XKB_KEY_ISO_Left_Tab:
		tab(st, true);
		break;
	case XKB_KEY_Return:
	case XKB_KEY_space:
		if (g->view_focus != SET_NONE)
			run(st, g->view_focus);
		else if (sym == XKB_KEY_space && g->player)
			run(st, VIEW_MEDIA);
		break;
	default:
		break;
	}
	if (st->win) ui_window_damage(st->win);
	return true;
}
