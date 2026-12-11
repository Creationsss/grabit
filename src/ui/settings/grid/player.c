// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/media.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct media_player {
	atomic_int refs;
	atomic_bool stop;
	atomic_bool paused;
	atomic_bool failed;
	pthread_mutex_t mu;
	pthread_cond_t cv;
	pid_t pid;
	char *ffmpeg;
	char *id;
	char *src;
	bool alpha;
	int box_w;
	int box_h;
	int w;
	int h;
	unsigned char *ready;
	unsigned char *back;
	unsigned seq;
	unsigned shown;
	struct media_info info;
};

static void player_unref(struct media_player *p) {
	if (atomic_fetch_sub(&p->refs, 1) != 1) return;
	free(p->ready);
	free(p->back);
	free(p->ffmpeg);
	free(p->id);
	free(p->src);
	pthread_cond_destroy(&p->cv);
	pthread_mutex_destroy(&p->mu);
	free(p);
}

static bool read_full(int fd, unsigned char *buf, size_t n) {
	size_t got = 0;
	while (got < n) {
		ssize_t r = read(fd, buf + got, n - got);
		if (r < 0 && errno == EINTR) continue;
		if (r <= 0) return false;
		got += (size_t)r;
	}
	return true;
}

static void premultiply(unsigned char *px, size_t n) {
	for (size_t i = 0; i < n; i++, px += 4) {
		unsigned a = px[3];
		if (a == 255) continue;
		px[0] = (unsigned char)((px[0] * a + 127) / 255);
		px[1] = (unsigned char)((px[1] * a + 127) / 255);
		px[2] = (unsigned char)((px[2] * a + 127) / 255);
	}
}

static int64_t ts_ms(const struct timespec *t) {
	return (int64_t)t->tv_sec * 1000 + t->tv_nsec / 1000000;
}

static void pace(struct media_player *p, struct timespec *next) {
	next->tv_nsec += 1000000000L / GRID_PLAY_FPS;
	if (next->tv_nsec >= 1000000000L) {
		next->tv_sec++;
		next->tv_nsec -= 1000000000L;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (ts_ms(&now) - ts_ms(next) > 250) *next = now;
	pthread_mutex_lock(&p->mu);
	while (!atomic_load(&p->stop)) {
		if (atomic_load(&p->paused)) {
			pthread_cond_wait(&p->cv, &p->mu);
			clock_gettime(CLOCK_MONOTONIC, next);
			continue;
		}
		if (pthread_cond_timedwait(&p->cv, &p->mu, next) == ETIMEDOUT) break;
	}
	pthread_mutex_unlock(&p->mu);
}

static bool fit_size(struct media_player *p, struct media_info *info) {
	if (!media_read_meta(p->id, info) || info->w <= 0 || info->h <= 0) {
		cairo_surface_t *poster = media_poster(p->ffmpeg, p->id, p->src, &p->stop, info);
		if (poster && (info->w <= 0 || info->h <= 0)) {
			info->w = cairo_image_surface_get_width(poster);
			info->h = cairo_image_surface_get_height(poster);
		}
		if (poster) cairo_surface_destroy(poster);
	}
	if (info->w <= 0 || info->h <= 0) return false;
	double s = (double)p->box_w / info->w;
	if ((double)p->box_h / info->h < s) s = (double)p->box_h / info->h;
	if (s > 1) s = 1;
	int w = (int)(info->w * s) & ~1, h = (int)(info->h * s) & ~1;
	p->w = w < 2 ? 2 : w;
	p->h = h < 2 ? 2 : h;
	return true;
}

static void play(struct media_player *p) {
	struct media_info info;
	if (!fit_size(p, &info)) return;
	size_t frame = (size_t)p->w * (size_t)p->h * 4;
	unsigned char *a = malloc(frame), *b = malloc(frame);
	if (!a || !b) {
		free(a);
		free(b);
		return;
	}
	pthread_mutex_lock(&p->mu);
	p->ready = a;
	p->back = b;
	p->info = info;
	pthread_mutex_unlock(&p->mu);
	char vf[128], fsrc[PATH_MAX + 8];
	snprintf(vf, sizeof vf, "fps=%d,scale=%d:%d:flags=bilinear,format=bgra", GRID_PLAY_FPS, p->w,
			 p->h);
	const char *const local[] = {"-loglevel", "error", "-stream_loop", "-1", NULL};
	const char *const pre[] = {"-loglevel", "error", NULL};
	const char *const tail[] = {"-map", "0:v:0", "-an", "-sn", "-vf", vf, "-f", "rawvideo",
								"-pix_fmt", "bgra", "pipe:1", NULL};
	char *argv[MEDIA_MAX_ARGS];
	media_ff_argv(argv, p->ffmpeg, media_is_url(p->src) ? pre : local, p->src, fsrc, sizeof fsrc, tail);
	struct timespec next;
	clock_gettime(CLOCK_MONOTONIC, &next);
	while (!atomic_load(&p->stop)) {
		int op[2];
		if (pipe2(op, O_CLOEXEC) != 0) return;
		pid_t pid = media_spawn_ff(argv, op[1], -1);
		close(op[1]);
		if (pid < 0) {
			close(op[0]);
			return;
		}
		pthread_mutex_lock(&p->mu);
		p->pid = pid;
		if (atomic_load(&p->stop)) kill(pid, SIGTERM);
		pthread_mutex_unlock(&p->mu);
		size_t frames = 0;
		while (!atomic_load(&p->stop) && read_full(op[0], p->back, frame)) {
			if (p->alpha) premultiply(p->back, (size_t)p->w * (size_t)p->h);
			pthread_mutex_lock(&p->mu);
			unsigned char *t = p->ready;
			p->ready = p->back;
			p->back = t;
			p->seq++;
			pthread_mutex_unlock(&p->mu);
			frames++;
			pace(p, &next);
		}
		close(op[0]);
		pthread_mutex_lock(&p->mu);
		p->pid = 0;
		pthread_mutex_unlock(&p->mu);
		media_stop_reap(pid);
		if (frames == 0) return;
	}
}

static void *play_thread(void *arg) {
	struct media_player *p = arg;
	play(p);
	if (!atomic_load(&p->stop)) atomic_store(&p->failed, true);
	player_unref(p);
	grid_thread_leave();
	return NULL;
}

struct media_player *player_start(const char *ffmpeg, const char *id, const char *src, int box_w,
								  int box_h) {
	struct media_player *p = calloc(1, sizeof *p);
	if (!p) return NULL;
	pthread_mutex_init(&p->mu, NULL);
	pthread_condattr_t ca;
	pthread_condattr_init(&ca);
	pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
	pthread_cond_init(&p->cv, &ca);
	pthread_condattr_destroy(&ca);
	atomic_store(&p->refs, 2);
	p->ffmpeg = strdup(ffmpeg);
	p->id = strdup(id);
	p->src = strdup(src);
	p->alpha = media_ends_with(src, ".gif");
	p->box_w = box_w > 64 ? box_w : 64;
	p->box_h = box_h > 64 ? box_h : 64;
	p->info.secs = -1;
	if (!p->ffmpeg || !p->id || !p->src || !grid_spawn(play_thread, p)) {
		atomic_store(&p->refs, 1);
		player_unref(p);
		return NULL;
	}
	return p;
}

bool player_frame(struct media_player *p, cairo_surface_t **surf) {
	pthread_mutex_lock(&p->mu);
	if (!p->ready || p->seq == p->shown) {
		pthread_mutex_unlock(&p->mu);
		return false;
	}
	if (!*surf || cairo_image_surface_get_width(*surf) != p->w ||
		cairo_image_surface_get_height(*surf) != p->h) {
		if (*surf) cairo_surface_destroy(*surf);
		*surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, p->w, p->h);
	}
	bool ok = cairo_surface_status(*surf) == CAIRO_STATUS_SUCCESS;
	if (ok) {
		cairo_surface_flush(*surf);
		unsigned char *d = cairo_image_surface_get_data(*surf);
		int stride = cairo_image_surface_get_stride(*surf);
		size_t row = (size_t)p->w * 4;
		for (int y = 0; y < p->h; y++)
			memcpy(d + (size_t)y * (size_t)stride, p->ready + (size_t)y * row, row);
		cairo_surface_mark_dirty(*surf);
	}
	p->shown = p->seq;
	pthread_mutex_unlock(&p->mu);
	return ok;
}

void player_toggle(struct media_player *p) {
	pthread_mutex_lock(&p->mu);
	atomic_store(&p->paused, !atomic_load(&p->paused));
	pthread_cond_broadcast(&p->cv);
	pthread_mutex_unlock(&p->mu);
}

bool player_paused(const struct media_player *p) {
	return atomic_load(&p->paused);
}

bool player_failed(const struct media_player *p) {
	return atomic_load(&p->failed);
}

int player_secs(struct media_player *p) {
	pthread_mutex_lock(&p->mu);
	int s = p->info.secs;
	pthread_mutex_unlock(&p->mu);
	return s;
}

void player_stop(struct media_player *p) {
	if (!p) return;
	atomic_store(&p->stop, true);
	pthread_mutex_lock(&p->mu);
	if (p->pid > 0) kill(p->pid, SIGTERM);
	pthread_cond_broadcast(&p->cv);
	pthread_mutex_unlock(&p->mu);
	player_unref(p);
}
