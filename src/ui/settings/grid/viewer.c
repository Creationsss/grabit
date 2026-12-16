// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "ui/cairo_util.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/window.h"
#include "util/paths.h"
#include "util/util.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define VIEW_PX 2400
#define PLAY_MAX_W 1600
#define PLAY_MAX_H 1000

struct view_job {
	atomic_int refs;
	atomic_bool stop;
	atomic_bool done;
	char *id;
	char *path;
	char *url;
	cairo_surface_t *out;
};

static void job_unref(struct view_job *j) {
	if (atomic_fetch_sub(&j->refs, 1) != 1) return;
	if (j->out) cairo_surface_destroy(j->out);
	free(j->id);
	free(j->path);
	free(j->url);
	free(j);
}

static void *view_thread(void *arg) {
	struct view_job *j = arg;
	if (j->path) {
		j->out = grid_load_fit(j->path, VIEW_PX);
	} else if (j->url && paths_mkdir_p(history_thumb_dir(), 0755) == 0) {
		char orig[PATH_MAX], part[PATH_MAX + 16];
		history_thumb_path(j->id, ".orig", orig, sizeof orig);
		if (orig[0] && access(orig, R_OK) != 0) {
			grid_temp_path(orig, part, sizeof part);
			if (grid_fetch(&j->stop, j->url, part) == 0) rename(part, orig);
			unlink(part);
		}
		if (orig[0] && !atomic_load(&j->stop) && access(orig, R_OK) == 0)
			j->out = grid_load_fit(orig, VIEW_PX);
	}
	atomic_store(&j->done, true);
	job_unref(j);
	grid_thread_leave();
	return NULL;
}

static void job_end(struct set_hist_grid *g) {
	if (!g->job) return;
	atomic_store(&g->job->stop, true);
	job_unref(g->job);
	g->job = NULL;
}

static void job_start(struct set_hist_grid *g, const struct history_entry *e) {
	job_end(g);
	bool file = history_has_file(e);
	bool media = media_entry(e);
	bool local = !media && grid_is_image(e->path) && file;
	bool link = !media && !file && e->kind == HISTORY_UPLOAD && e->url;
	if (!local && !link) return;
	struct view_job *j = calloc(1, sizeof *j);
	if (!j) return;
	atomic_store(&j->refs, 2);
	j->id = strdup(e->id);
	j->path = local ? strdup(e->path) : NULL;
	j->url = link ? strdup(e->url) : NULL;
	if (!j->id || !grid_spawn(view_thread, j)) {
		atomic_store(&j->refs, 1);
		job_unref(j);
		return;
	}
	g->job = j;
}

static void drop_image(struct set_hist_grid *g) {
	if (g->view_img) cairo_surface_destroy(g->view_img);
	g->view_img = NULL;
	free(g->view_img_id);
	g->view_img_id = NULL;
}

static void play_end(struct set_hist_grid *g) {
	player_stop(g->player);
	g->player = NULL;
	if (g->frame) cairo_surface_destroy(g->frame);
	g->frame = NULL;
	g->play_failed = false;
}

void viewer_play_start(struct settings_state *st, const struct history_entry *e) {
	struct set_hist_grid *g = st->grid;
	const char *src = media_entry(e) ? media_source(e) : NULL;
	if (g->player || g->play_failed || !g->ffmpeg || !src) return;
	double scale = set_ui_scale(st);
	int bw = (int)(g->img.w * scale), bh = (int)(g->img.h * scale);
	g->player = player_start(g->ffmpeg, e->id, src, bw < PLAY_MAX_W ? bw : PLAY_MAX_W,
							 bh < PLAY_MAX_H ? bh : PLAY_MAX_H);
	g->play_failed = g->player == NULL;
	set_arm_timer(st);
}

void viewer_free(struct set_hist_grid *g) {
	play_end(g);
	job_end(g);
	drop_image(g);
	free(g->view_id);
	g->view_id = NULL;
}

void viewer_show(struct settings_state *st, size_t entry) {
	struct set_hist_grid *g = st->grid;
	if (!g || entry >= st->hist.n) return;
	if (!g->view_id || strcmp(g->view_id, st->hist.v[entry].id) != 0) play_end(g);
	free(g->view_id);
	g->view_id = strdup(st->hist.v[entry].id);
	g->view = g->view_id ? entry : SET_NONE;
	g->sel = entry;
	g->view_hover = g->view_press = g->view_focus = SET_NONE;
	g->view_tip_at = 0;
	g->view_shown_at = grabit_now_ms();
	if (st->win) ui_window_damage(st->win);
}

void viewer_close(struct settings_state *st) {
	viewer_free(st->grid);
	st->grid->view = SET_NONE;
	if (st->win) ui_window_damage(st->win);
}

bool set_hist_view_shown(const struct settings_state *st) {
	return st->grid && st->grid->view_id && st->grid->view < st->hist.n;
}

bool viewer_poll(struct settings_state *st) {
	struct set_hist_grid *g = st->grid;
	bool redraw = false;
	if (g->job && atomic_load(&g->job->done)) {
		struct view_job *j = g->job;
		if (j->out && g->view_img_id && strcmp(g->view_img_id, j->id) == 0) {
			if (g->view_img) cairo_surface_destroy(g->view_img);
			g->view_img = j->out;
			j->out = NULL;
		}
		job_unref(j);
		g->job = NULL;
		redraw = true;
	}
	if (g->view_tip_at && !g->tip_drawn && grabit_now_ms() >= g->view_tip_at) {
		g->tip_drawn = true;
		redraw = true;
	}
	if (g->player && player_frame(g->player, &g->frame)) redraw = true;
	if (g->player && player_failed(g->player)) {
		player_stop(g->player);
		g->player = NULL;
		g->play_failed = true;
		redraw = true;
	}
	return redraw;
}

bool set_hist_playing(const struct settings_state *st) {
	const struct set_hist_grid *g = st->grid;
	return g && g->player && !player_paused(g->player) && set_hist_view_shown(st);
}

bool viewer_busy(const struct settings_state *st) {
	const struct set_hist_grid *g = st->grid;
	return g->job || set_hist_playing(st) ||
		   (g->view_tip_at && !g->tip_drawn && set_hist_view_shown(st));
}

cairo_surface_t *viewer_image(struct set_hist_grid *g, const struct history_entry *e) {
	if (g->view_img_id && strcmp(g->view_img_id, e->id) == 0) return g->view_img;
	drop_image(g);
	g->view_img_id = strdup(e->id);
	char cache[PATH_MAX];
	history_thumb_path(e->id, ".png", cache, sizeof cache);
	cairo_surface_t *t = thumbs_get(g->th, g->view);
	if (access(cache, R_OK) == 0)
		g->view_img = grid_load_fit(cache, VIEW_PX);
	else if (t)
		g->view_img = cairo_surface_reference(t);
	job_start(g, e);
	return g->view_img;
}

size_t viewer_neighbour(const struct settings_state *st, int dir) {
	const struct set_hist_grid *g = st->grid;
	size_t pos = grid_order_pos(g, g->view);
	if (pos == SET_NONE) return SET_NONE;
	if (dir < 0) return pos > 0 ? g->items[pos - 1].entry : SET_NONE;
	return pos + 1 < g->n_items ? g->items[pos + 1].entry : SET_NONE;
}
