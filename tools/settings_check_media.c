// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "settings_check.h"

#include "config/config.h"
#include "history/history.h"
#include "ui/settings/grid/grid.h"
#include "ui/settings/upload/queue.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cairo/cairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static void pump(cairo_t *cr, int ms, bool (*done)(void)) {
	int64_t end = grabit_now_ms() + ms;
	while (grabit_now_ms() < end) {
		set_draw(&sc_win, cr, 1000, 720);
		set_hist_poll_thumbs(&sc_st);
		if (done && done()) return;
		usleep(20000);
	}
}

static size_t entry_of(const char *path) {
	for (size_t i = 0; i < sc_st.hist.n; i++)
		if (sc_st.hist.v[i].path && strcmp(sc_st.hist.v[i].path, path) == 0) return i;
	return SET_NONE;
}

static size_t g_clip, g_gif, g_bad;

static bool thumbs_settled(void) {
	struct grid_thumbs *t = sc_st.grid ? sc_st.grid->th : NULL;
	return t && thumbs_get(t, g_clip) && thumbs_get(t, g_gif) && !thumbs_pending(t, g_bad);
}

static bool have_frame(void) {
	return sc_st.grid && sc_st.grid->frame;
}

static bool play_failed(void) {
	return sc_st.grid && sc_st.grid->play_failed;
}

static bool ffmpeg_make(const char *args, const char *out) {
	char cmd[1400];
	snprintf(cmd, sizeof cmd, "ffmpeg -nostdin -hide_banner -loglevel error -y %s '%s'", args, out);
	return system(cmd) == 0;
}

void sc_check_media(void) {
	if (!grabit_in_path("ffmpeg")) {
		printf("skipping the media checks: ffmpeg is not installed\n");
		return;
	}
	char clip[600], gif[600], bad[600], meta[700];
	snprintf(clip, sizeof clip, "%s/clip.mp4", sc_root);
	snprintf(gif, sizeof gif, "%s/anim.gif", sc_root);
	snprintf(bad, sizeof bad, "%s/broken.mp4", sc_root);
	bool made = ffmpeg_make("-f lavfi -i testsrc=size=320x240:rate=30:duration=2 -c:v mpeg4", clip) &&
				ffmpeg_make("-f lavfi -i testsrc=size=80x60:rate=10:duration=1", gif);
	sc_write_file(bad, "this is not a video");
	sc_check(made, "ffmpeg should make the test clip and gif");
	if (!made) return;
	history_clear(HISTORY_ALL);
	struct config rc = {0};
	history_record_file(&rc, clip, true);
	history_record_file(&rc, gif, false);
	history_record_file(&rc, bad, true);
	sc_open_settings("");
	sc_st.page = sc_st.history_page;
	sc_st.view_h = 720;
	set_hist_grid_h(&sc_st);
	g_clip = entry_of(clip);
	g_gif = entry_of(gif);
	g_bad = entry_of(bad);
	sc_check(g_clip != SET_NONE && g_gif != SET_NONE && g_bad != SET_NONE, "the three media entries should load");
	if (g_clip == SET_NONE || g_gif == SET_NONE || g_bad == SET_NONE) {
		settings_state_close(&sc_st);
		return;
	}
	cairo_surface_t *frame = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1000, 720);
	cairo_t *cr = cairo_create(frame);
	pump(cr, 15000, thumbs_settled);
	struct set_hist_grid *g = sc_st.grid;
	sc_check(thumbs_get(g->th, g_clip) != NULL, "a recording should get a thumbnail from its first frame");
	sc_check(thumbs_secs(g->th, g_clip) == 2, "a 2 second recording should report 2 seconds, got %d",
			 thumbs_secs(g->th, g_clip));
	sc_check(thumbs_get(g->th, g_gif) != NULL, "a gif should get a thumbnail");
	sc_check(media_entry(&sc_st.hist.v[g_gif]) && media_is_gif(&sc_st.hist.v[g_gif]), "a .gif file should count as media");
	sc_check(!thumbs_get(g->th, g_bad) && !thumbs_pending(g->th, g_bad), "a broken video should settle with no thumbnail");
	history_thumb_path(sc_st.hist.v[g_bad].id, ".none", meta, sizeof meta);
	sc_check(access(meta, F_OK) == 0, "a broken video should be marked so it is not retried");
	history_thumb_path(sc_st.hist.v[g_clip].id, ".meta", meta, sizeof meta);
	sc_check(access(meta, F_OK) == 0, "the duration should be cached next to the thumbnail");

	viewer_show(&sc_st, g_clip);
	pump(cr, 8000, have_frame);
	sc_check(g->frame != NULL, "the viewer should play the recording");
	if (g->frame) {
		int w = cairo_image_surface_get_width(g->frame), h = cairo_image_surface_get_height(g->frame);
		sc_check(w <= 320 && h <= 240 && w > 0 && abs(w * 3 - h * 4) <= 8,
				 "playback should keep the clip's 4:3 shape without upscaling, got %dx%d", w, h);
	}
	sc_check(g->player && player_secs(g->player) == 2, "the viewer should know the clip is 2 seconds");
	sc_check(set_hist_playing(&sc_st), "a playing clip should keep the window ticking");
	set_on_key(&sc_win, XKB_KEY_space, 0);
	sc_check(g->player && player_paused(g->player) && !set_hist_playing(&sc_st), "space should pause playback");
	pump(cr, 200, NULL);
	bool moved = false;
	for (int i = 0; i < 15 && g->player; i++) {
		usleep(20000);
		moved |= player_frame(g->player, &g->frame);
	}
	sc_check(!moved, "no new frames should arrive while paused");
	set_on_key(&sc_win, XKB_KEY_space, 0);
	moved = false;
	for (int i = 0; i < 50 && g->player && !moved; i++) {
		usleep(20000);
		moved = player_frame(g->player, &g->frame);
	}
	sc_check(moved, "space should resume playback");
	set_draw(&sc_win, cr, 1000, 720);
	sc_check(cairo_status(cr) == CAIRO_STATUS_SUCCESS, "drawing a playing clip should keep cairo healthy");

	viewer_show(&sc_st, g_gif);
	sc_check(g->frame == NULL && g->player == NULL, "moving to another entry should stop the old player");
	pump(cr, 8000, have_frame);
	sc_check(g->frame != NULL, "the viewer should animate a gif");

	viewer_show(&sc_st, g_bad);
	pump(cr, 8000, play_failed);
	sc_check(g->play_failed && !g->frame, "a broken video should say it cannot be played");
	set_draw(&sc_win, cr, 1000, 720);

	struct upq_file f = {.path = strdup(clip)};
	upq_load_preview(&sc_st, &f);
	sc_check(f.job && !f.thumb, "a video preview should load off the ui thread");
	for (int i = 0; i < 400 && f.job && !media_job_take(f.job, &f.thumb); i++)
		usleep(20000);
	media_job_end(f.job);
	sc_check(f.thumb != NULL, "the upload page should preview a video's first frame");
	if (f.thumb) cairo_surface_destroy(f.thumb);
	free(f.path);
	free(f.mime);

	viewer_close(&sc_st);
	cairo_destroy(cr);
	cairo_surface_destroy(frame);
	settings_state_close(&sc_st);
	int status;
	sc_check(waitpid(-1, &status, WNOHANG) == -1, "every ffmpeg should be reaped once the window closes");

	sc_open_settings("[recording]\nffmpeg = \"/no/such/ffmpeg\"\n");
	sc_st.page = sc_st.history_page;
	sc_st.view_h = 720;
	set_hist_grid_h(&sc_st);
	size_t c = entry_of(clip);
	sc_check(c != SET_NONE && !thumbs_pending(sc_st.grid->th, c) && !thumbs_get(sc_st.grid->th, c),
			 "without ffmpeg a recording should keep its plain tile");
	settings_state_close(&sc_st);
	history_clear(HISTORY_ALL);
	unlink(clip);
	unlink(gif);
	unlink(bad);
}
