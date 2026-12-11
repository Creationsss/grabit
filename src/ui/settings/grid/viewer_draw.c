// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "ui/cairo_util.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "util/util.h"

#include <stdio.h>
#include <string.h>

static void arrow(cairo_t *cr, double cx, double cy, double size, int dir) {
	ui_round_stroke(cr, 2.5);
	cairo_move_to(cr, cx - dir * size * 0.25, cy - size / 2);
	cairo_line_to(cr, cx + dir * size * 0.25, cy);
	cairo_line_to(cr, cx - dir * size * 0.25, cy + size / 2);
	cairo_stroke(cr);
}

static void round_button(cairo_t *cr, struct set_rect r, bool hot) {
	cairo_set_source_rgba(cr, GUI_C_SHADE, hot ? 0.85 : 0.6);
	cairo_arc(cr, r.x + r.w / 2, r.y + r.h / 2, r.w / 2, 0, 6.283185307);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, GUI_C_TEXT, hot ? 1.0 : 0.85);
}

static const char *icon_tip(size_t what) {
	return what == VIEW_PREV ? "Previous (Left)" : what == VIEW_NEXT ? "Next (Right)"
																	 : "Close (Esc)";
}

void set_hist_view_draw(struct settings_state *st, cairo_t *cr, double w, double h) {
	if (!set_hist_view_shown(st)) return;
	struct set_hist_grid *g = st->grid;
	const struct history_entry *e = &st->hist.v[g->view];
	cairo_set_source_rgba(cr, GUI_C_SHADE, 0.6);
	cairo_paint(cr);
	double m = w < 700 ? 12 : 32, rad = grabit_ui_radius(GUI_R_PANEL), pad = 16;
	g->panel = (struct set_rect){m, m, w - m * 2, h - m * 2};
	struct set_rect p = g->panel;
	cairo_set_source_rgba(cr, GUI_C_POPOVER, 1.0);
	ui_fill_rect(cr, p.x, p.y, p.w, p.h, rad);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.14);
	ui_stroke_rect(cr, p.x, p.y, p.w, p.h, rad, 1.0);

	double tw = p.w - pad * 2;
	size_t pos = grid_order_pos(g, g->view);
	char count[48], when[32], where[512], meta[200], size[32] = "";
	if (pos != SET_NONE)
		snprintf(count, sizeof count, "%zu of %zu", pos + 1, g->n_items);
	else
		count[0] = '\0';
	double cw = ui_text_width(cr, count, 11.5, CAIRO_FONT_WEIGHT_NORMAL);
	set_hist_when(e->time, when, sizeof when);
	grabit_tilde_path(e->path, where, sizeof where);
	if (g->view < g->n_sizes && g->sizes[g->view] >= 0) grid_size_text(g->sizes[g->view], size, sizeof size);
	char len[24];
	int secs = g->player ? player_secs(g->player) : -1;
	media_secs_text(secs >= 0 ? secs : thumbs_secs(g->th, g->view), len, sizeof len);
	snprintf(meta, sizeof meta, "%s%s%s%s%s%s%s", when, e->service ? " \xc2\xb7 " : "",
			 e->service ? e->service : "", size[0] ? " \xc2\xb7 " : "", size,
			 len[0] ? " \xc2\xb7 " : "", len);
	char url[2][GRID_WRAP_W], path[2][GRID_WRAP_W];
	size_t nu = e->url ? grid_wrap(cr, e->url, tw, 11.5, url, 2) : 0;
	if (e->path && !history_has_file(e))
		strncat(where, " (file is gone)", sizeof where - strlen(where) - 1);
	size_t np = e->path ? grid_wrap(cr, where, tw, 11.5, path, 2) : 0;

	g->n_acts = set_hist_actions(e, g->acts);
	double bh = 30, gap = 8, bx = 0, rows = 1;
	double bw[SET_MAX_ACTIONS];
	for (size_t i = 0; i < g->n_acts; i++) {
		bw[i] = ui_text_width(cr, g->acts[i].label, 12.5, CAIRO_FONT_WEIGHT_NORMAL) + 26;
		if (bx > 0 && bx + bw[i] > tw) {
			rows++;
			bx = 0;
		}
		bx += bw[i] + gap;
	}
	double info = 22 + 18 + (double)(nu + np) * 17 + 10 + rows * (bh + gap);
	struct set_rect img = {p.x + pad, p.y + pad, tw, p.h - pad * 2 - info};
	bool was = g->job != NULL;
	g->img = img;
	cairo_surface_t *s = img.h > 40 ? viewer_image(g, e) : NULL;
	if (g->job && !was) set_arm_timer(st);
	if (img.h > 40) viewer_play_start(st, e);
	if (g->frame) s = g->frame;
	if (s) grid_draw_image(cr, s, img.x, img.y, img.w, img.h, 0, false);
	const char *note = g->job					? "loading full size\xe2\x80\xa6"
					   : g->player && !g->frame ? "loading\xe2\x80\xa6"
					   : g->play_failed			? "this video could not be played"
												: NULL;
	if (s && note)
		ui_draw_text_fit(cr, img.x + 12, img.y + 12, img.w - 24, note, 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.7);
	if (s && g->player && g->frame && player_paused(g->player))
		grid_play(cr, img.x + img.w / 2, img.y + img.h / 2, 56, 0.85);
	if (!s && img.h > 40) {
		bool file = history_has_file(e);
		const char *msg = g->play_failed										  ? file ? "this video could not be played" : "no preview for this link"
						  : g->player || g->job || thumbs_pending(g->th, g->view) ? "loading\xe2\x80\xa6"
						  : media_entry(e)										  ? NULL
						  : file												  ? "this file could not be read"
						  : e->kind == HISTORY_UPLOAD							  ? "no preview for this link"
																				  : "file is gone";
		if (msg)
			grid_centered(cr, img.x, img.y + img.h / 2, img.w, msg, 14, 0.5);
		else
			grid_play(cr, img.x + img.w / 2, img.y + img.h / 2, 56, 0.5);
	}

	double nav = 40;
	bool keys = st->focus_visible;
	g->prev = g->next = (struct set_rect){0};
	for (int dir = -1; dir <= 1; dir += 2) {
		struct set_rect *b = dir < 0 ? &g->prev : &g->next;
		size_t id = dir < 0 ? VIEW_PREV : VIEW_NEXT;
		if (img.h <= nav || viewer_neighbour(st, dir) == SET_NONE) continue;
		*b = (struct set_rect){dir < 0 ? img.x + 10 : img.x + img.w - 10 - nav,
							   img.y + img.h / 2 - nav / 2, nav, nav};
		round_button(cr, *b, g->view_hover == id);
		arrow(cr, b->x + nav / 2, b->y + nav / 2, 16, dir);
		if (keys && g->view_focus == id) grid_focus_ring(cr, *b, true);
	}
	g->close = (struct set_rect){p.x + p.w - pad - 32 - 6, p.y + pad + 6, 32, 32};
	round_button(cr, g->close, g->view_hover == VIEW_CLOSE);
	grabit_cairo_cross(cr, g->close.x + 16, g->close.y + 16, 6, 2.0);
	if (keys && g->view_focus == VIEW_CLOSE) grid_focus_ring(cr, g->close, true);

	double iy = img.y + img.h + 12;
	ui_draw_text_fit(cr, img.x + img.w - cw, iy + 2, cw + 1, count, 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.5);
	ui_draw_text_fit(cr, img.x, iy, tw - cw - 16, set_hist_name(e), 15, CAIRO_FONT_WEIGHT_BOLD, 0.95);
	iy += 22;
	ui_draw_text_fit(cr, img.x, iy, tw, meta, 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.6);
	iy += 18;
	for (size_t i = 0; i < nu; i++, iy += 17)
		ui_draw_text_fit(cr, img.x, iy, tw, url[i], 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.6);
	for (size_t i = 0; i < np; i++, iy += 17)
		ui_draw_text_fit(cr, img.x, iy, tw, path[i], 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.6);
	iy += 10;
	bx = img.x;
	for (size_t i = 0; i < g->n_acts; i++) {
		if (bx > img.x && bx + bw[i] > img.x + tw) {
			bx = img.x;
			iy += bh + gap;
		}
		g->btn[i] = (struct set_rect){bx, iy, bw[i], bh};
		ui_button_draw(cr, bx, iy, bw[i], bh, g->acts[i].label, g->view_hover == i,
					   g->view_press == i);
		if (keys && g->view_focus == i) grid_focus_ring(cr, g->btn[i], false);
		bx += bw[i] + gap;
	}

	size_t tip = g->view_hover;
	if ((tip == VIEW_PREV || tip == VIEW_NEXT || tip == VIEW_CLOSE) && g->view_tip_at &&
		grabit_now_ms() >= g->view_tip_at) {
		struct set_rect b = tip == VIEW_PREV ? g->prev : tip == VIEW_NEXT ? g->next
																		  : g->close;
		const char *text = icon_tip(tip);
		double lw = ui_text_width(cr, text, 11.5, CAIRO_FONT_WEIGHT_NORMAL) + 16;
		double lx = b.x + b.w / 2 - lw / 2;
		if (lx + lw > p.x + p.w - 4) lx = p.x + p.w - 4 - lw;
		if (lx < p.x + 4) lx = p.x + 4;
		double ly = b.y + b.h + 6;
		cairo_set_source_rgba(cr, GUI_C_SURFACE, 1.0);
		ui_fill_rect(cr, lx, ly, lw, 24, grabit_ui_radius(GUI_R_BTN));
		ui_draw_text_fit(cr, lx + 8, ly + 4, lw, text, 11.5, CAIRO_FONT_WEIGHT_NORMAL, 0.9);
	}
}
