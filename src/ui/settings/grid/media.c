// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/media.h"

#include "capture/save.h"
#include "config/config.h"
#include "record/rec_cfg.h"
#include "util/paths.h"
#include "util/util.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

bool media_is_url(const char *s) {
	return s && (strncasecmp(s, "http://", 7) == 0 || strncasecmp(s, "https://", 8) == 0);
}

bool media_ends_with(const char *s, const char *ext) {
	size_t n = media_is_url(s) ? strcspn(s, "?#") : strlen(s), l = strlen(ext);
	return n >= l && strncasecmp(s + n - l, ext, l) == 0;
}

bool media_path(const char *path) {
	static const char *const EXTS[] = {".gif", ".mp4", ".webm", ".mkv", ".mov", ".m4v", ".avi"};
	for (size_t i = 0; path && i < sizeof EXTS / sizeof *EXTS; i++)
		if (media_ends_with(path, EXTS[i])) return true;
	return false;
}

bool media_entry(const struct history_entry *e) {
	return e->kind != HISTORY_OCR &&
		   (e->video || media_path(e->path) || (media_is_url(e->url) && media_path(e->url)));
}

bool media_is_gif(const struct history_entry *e) {
	const char *s = e->path ? e->path : e->url;
	return s && media_ends_with(s, ".gif");
}

const char *media_source(const struct history_entry *e) {
	if (history_has_file(e)) return e->path;
	return e->kind == HISTORY_UPLOAD && media_is_url(e->url) ? e->url : NULL;
}

char *media_ffmpeg(struct config *cfg) {
	const char *bin = rec_cfg_ffmpeg(cfg);
	return grabit_in_path(bin) ? strdup(bin) : NULL;
}

void media_secs_text(int secs, char *out, size_t n) {
	if (secs < 0)
		snprintf(out, n, "%s", "");
	else
		grabit_format_duration(secs, out, n);
}

bool media_read_meta(const char *id, struct media_info *info) {
	char path[PATH_MAX];
	history_thumb_path(id, ".meta", path, sizeof path);
	FILE *f = path[0] ? fopen(path, "re") : NULL;
	if (!f) return false;
	struct media_info m = {.secs = -1};
	bool ok = fscanf(f, "%d %d %d", &m.secs, &m.w, &m.h) == 3;
	fclose(f);
	if (ok) *info = m;
	return ok;
}

static void write_meta(const char *id, const struct media_info *info) {
	char path[PATH_MAX], buf[64];
	history_thumb_path(id, ".meta", path, sizeof path);
	int n = snprintf(buf, sizeof buf, "%d %d %d\n", info->secs, info->w, info->h);
	if (path[0] && n > 0) (void)paths_atomic_write(path, buf, (size_t)n);
}

cairo_surface_t *media_poster(const char *ffmpeg, const char *id, const char *src,
							  atomic_bool *stop, struct media_info *info) {
	*info = (struct media_info){.secs = -1};
	char cache[PATH_MAX], none[PATH_MAX], part[PATH_MAX + 16];
	history_thumb_path(id, ".png", cache, sizeof cache);
	history_thumb_path(id, ".none", none, sizeof none);
	if (!cache[0] || !none[0]) return NULL;
	if (access(cache, R_OK) == 0) {
		cairo_surface_t *s = grabit_load_image_surface(cache, "history");
		if (s) {
			media_read_meta(id, info);
			return s;
		}
		unlink(cache);
	}
	if (access(none, F_OK) == 0 || paths_mkdir_p(history_thumb_dir(), 0755) != 0) return NULL;
	grid_temp_path(cache, part, sizeof part);
	int rc = media_grab(ffmpeg, src, part, GRID_CACHE_PX, media_is_url(src) ? 20000 : 8000, stop,
						info);
	cairo_surface_t *s = rc == 0 ? grabit_load_image_surface(part, "history") : NULL;
	if (s) {
		if (rename(part, cache) != 0) unlink(part);
		write_meta(id, info);
		return s;
	}
	unlink(part);
	if (rc > 0 && !media_is_url(src) && !(stop && atomic_load(stop))) grid_mark_none(id);
	return NULL;
}

struct media_job {
	atomic_int refs;
	atomic_bool stop;
	atomic_bool done;
	char *ffmpeg;
	char *path;
	int max;
	cairo_surface_t *out;
};

static void job_unref(struct media_job *j) {
	if (atomic_fetch_sub(&j->refs, 1) != 1) return;
	if (j->out) cairo_surface_destroy(j->out);
	free(j->ffmpeg);
	free(j->path);
	free(j);
}

static void *job_thread(void *arg) {
	struct media_job *j = arg;
	char base[PATH_MAX], part[PATH_MAX + 16];
	snprintf(base, sizeof base, "%s/preview.png", history_thumb_dir());
	if (paths_mkdir_p(history_thumb_dir(), 0755) == 0) {
		grid_temp_path(base, part, sizeof part);
		struct media_info info;
		if (media_grab(j->ffmpeg, j->path, part, j->max, 8000, &j->stop, &info) == 0)
			j->out = grabit_load_image_surface(part, "upload");
		unlink(part);
	}
	atomic_store(&j->done, true);
	job_unref(j);
	grid_thread_leave();
	return NULL;
}

struct media_job *media_job_start(const char *ffmpeg, const char *path, int max) {
	struct media_job *j = calloc(1, sizeof *j);
	if (!j) return NULL;
	atomic_store(&j->refs, 2);
	j->ffmpeg = strdup(ffmpeg);
	j->path = strdup(path);
	j->max = max;
	if (!j->ffmpeg || !j->path || !grid_spawn(job_thread, j)) {
		atomic_store(&j->refs, 1);
		job_unref(j);
		return NULL;
	}
	return j;
}

bool media_job_take(struct media_job *j, cairo_surface_t **out) {
	if (!atomic_load(&j->done)) return false;
	*out = j->out;
	j->out = NULL;
	return true;
}

void media_job_end(struct media_job *j) {
	if (!j) return;
	atomic_store(&j->stop, true);
	job_unref(j);
}
