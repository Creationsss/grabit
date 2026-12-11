// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "config/config.h"
#include "ui/cairo_util.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/window.h"
#include "util/util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define DWELL_MS 350

const char *const GRID_TYPE_LABELS[GT_COUNT] = {"All", "Uploads", "Saved", "Recordings"};
const char *const GRID_DATE_LABELS[GD_COUNT] = {"Any time", "Today", "Past 7 days",
												"Past 30 days", "This year"};
const char *const GRID_SIZE_LABELS[GS_COUNT] = {"Any size", "Under 1 MB", "1 to 10 MB",
												"Over 10 MB"};

void grid_draw_image(cairo_t *cr, cairo_surface_t *s, double x, double y, double w, double h,
					 double rad, bool cover) {
	int iw = cairo_image_surface_get_width(s), ih = cairo_image_surface_get_height(s);
	double sx = w / iw, sy = h / ih;
	double sc = cover ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy);
	double dw = iw * sc, dh = ih * sc;
	cairo_save(cr);
	if (cover)
		grabit_cairo_rect_r(cr, x, y, w, h, rad);
	else
		grabit_cairo_rect_r(cr, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, rad);
	cairo_clip(cr);
	cairo_translate(cr, x + (w - dw) / 2, y + (h - dh) / 2);
	cairo_scale(cr, sc, sc);
	cairo_set_source_surface(cr, s, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	cairo_restore(cr);
}

void grid_centered(cairo_t *cr, double x, double cy, double w, const char *text, double size,
				   double alpha) {
	double tw = ui_text_width(cr, text, size, CAIRO_FONT_WEIGHT_NORMAL);
	if (tw > w) tw = w;
	ui_draw_text_fit(cr, x + (w - tw) / 2, cy - size * 0.7, w, text, size, CAIRO_FONT_WEIGHT_NORMAL,
					 alpha);
}

void grid_play(cairo_t *cr, double cx, double cy, double size, double alpha) {
	cairo_set_source_rgba(cr, GUI_C_TEXT, alpha);
	cairo_move_to(cr, cx - size * 0.4, cy - size / 2);
	cairo_line_to(cr, cx + size * 0.5, cy);
	cairo_line_to(cr, cx - size * 0.4, cy + size / 2);
	cairo_close_path(cr);
	cairo_fill(cr);
}

size_t grid_wrap(cairo_t *cr, const char *text, double w, double size, char lines[][GRID_WRAP_W],
				 size_t max) {
	ui_set_font(cr, size, CAIRO_FONT_WEIGHT_NORMAL);
	size_t n = 0;
	const char *p = text ? text : "";
	while (*p && n < max) {
		size_t len = strlen(p), best = 0;
		if (len > GRID_WRAP_W - 8) len = GRID_WRAP_W - 8;
		char buf[GRID_WRAP_W];
		for (size_t j = 1; j <= len; j++) {
			if (grabit_utf8_valid_prefix(p, j) != j) continue;
			memcpy(buf, p, j);
			buf[j] = '\0';
			cairo_text_extents_t ext;
			cairo_text_extents(cr, buf, &ext);
			if (ext.x_advance > w) break;
			best = j;
		}
		if (best == 0) best = grabit_utf8_valid_prefix(p, 4) ? grabit_utf8_valid_prefix(p, 4) : 1;
		bool cut = n + 1 == max && p[best];
		if (cut && best > 3) best = grabit_utf8_prev(p, grabit_utf8_prev(p, best));
		memcpy(lines[n], p, best);
		lines[n][best] = '\0';
		if (cut) strcat(lines[n], "\xe2\x80\xa6");
		n++;
		p += best;
	}
	return n;
}

void grid_focus_ring(cairo_t *cr, struct set_rect r, bool round) {
	grabit_ui_accent(cr, 0.9);
	cairo_set_line_width(cr, 2.0);
	if (round) {
		cairo_new_sub_path(cr);
		cairo_arc(cr, r.x + r.w / 2, r.y + r.h / 2, r.w / 2 + 3, 0, 6.283185307);
	} else {
		grabit_cairo_rect_r(cr, r.x - 3, r.y - 3, r.w + 6, r.h + 6, grabit_ui_radius(GUI_R_BTN) + 3);
	}
	cairo_stroke(cr);
}

void grid_size_text(int64_t bytes, char *out, size_t n) {
	if (bytes < 1024)
		snprintf(out, n, "%lld B", (long long)bytes);
	else if (bytes < 1024 * 1024)
		snprintf(out, n, "%.0f KB", bytes / 1024.0);
	else
		snprintf(out, n, "%.1f MB", bytes / (1024.0 * 1024.0));
}

size_t grid_order_pos(const struct set_hist_grid *g, size_t entry) {
	for (size_t i = 0; i < g->n_items; i++)
		if (g->items[i].entry == entry) return i;
	return SET_NONE;
}

int grid_want_px(const struct settings_state *st) {
	double scale = set_ui_scale(st);
	return (int)(GRID_TILE * (scale > 1 ? scale : 1) + 0.5);
}

bool grid_filtered(const struct set_hist_grid *g) {
	return g->query.len || g->type != GT_ALL || g->service[0] || g->date != GD_ANY ||
		   g->size != GS_ANY;
}

void set_hist_grid_free(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	if (!g) return;
	thumbs_release(g->th);
	viewer_free(g);
	if (g->big) cairo_surface_destroy(g->big);
	free(g->big_id);
	free(g->ffmpeg);
	free(g->sizes);
	free(g->items);
	free(g->heads);
	free(g);
	st->grid = NULL;
	grid_threads_wait(1500);
}

void set_hist_grid_sync(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	if (!g) {
		g = calloc(1, sizeof *g);
		if (!g) return;
		g->hover = g->sel = g->view = g->bar_hover = g->focus_stop = SET_NONE;
		g->view_hover = g->view_press = g->view_focus = SET_NONE;
		st->grid = g;
	}
	if (st->popup == POPUP_ACTIONS) {
		st->popup = POPUP_NONE;
		free(st->popup_arg);
		st->popup_arg = NULL;
		g->tile_menu = false;
	}
	struct grid_thumbs *old = g->th;
	free(g->ffmpeg);
	g->ffmpeg = media_ffmpeg(&st->cfg);
	g->th = thumbs_new(&st->hist, old, grid_want_px(st), g->ffmpeg);
	thumbs_release(old);
	thumbs_start(g->th);

	int64_t *sizes = realloc(g->sizes, (st->hist.n ? st->hist.n : 1) * sizeof *sizes);
	if (sizes) {
		g->sizes = sizes;
		g->n_sizes = st->hist.n;
		for (size_t i = 0; i < st->hist.n; i++) {
			struct stat sb;
			const char *p = st->hist.v[i].path;
			sizes[i] = p && stat(p, &sb) == 0 ? (int64_t)sb.st_size : -1;
		}
	}
	g->view = SET_NONE;
	for (size_t i = 0; g->view_id && i < st->hist.n; i++)
		if (strcmp(st->hist.v[i].id, g->view_id) == 0) g->view = i;
	if (g->view == SET_NONE) viewer_free(g);
	g->hover = g->sel = SET_NONE;
	g->dirty = true;
	if (st->win) {
		set_arm_timer(st);
		ui_window_damage(st->win);
	}
}

bool grid_preview_due(const struct settings_state *st) {
	const struct set_hist_grid *g = st->grid;
	return g && g->hover != SET_NONE && st->popup == POPUP_NONE && !g->view_id &&
		   grabit_now_ms() - g->hover_at >= DWELL_MS;
}

bool set_hist_typing(const struct settings_state *st) {
	return st->grid && st->grid->typing;
}

bool set_hist_busy(const struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	if (!g) return false;
	return thumbs_busy(g->th) || viewer_busy(st) ||
		   (g->hover != SET_NONE && !g->previewed && st->popup == POPUP_NONE);
}

bool set_hist_poll_thumbs(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	if (!g) return false;
	bool redraw = thumbs_poll(g->th) && st->page == st->history_page;
	if (!g->previewed && grid_preview_due(st)) redraw = true;
	if (viewer_poll(st)) redraw = true;
	return redraw;
}
