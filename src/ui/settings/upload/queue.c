// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "clipboard/clipboard.h"
#include "ui/settings/grid/grid.h"
#include "ui/window.h"
#include "upload/upload.h"
#include "util/mime.h"
#include "util/util.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int add_path(struct settings_state *st, const char *text, char *err, size_t n) {
	struct set_upq *q = st->upq;
	char *path = set_resolve_path(text);
	struct stat sb;
	if (!path || stat(path, &sb) != 0) {
		snprintf(err, n, "%s: no such file", text);
		free(path);
		return -1;
	}
	if (!S_ISREG(sb.st_mode)) {
		snprintf(err, n, "%s is a folder, not a file", grabit_basename(path));
		free(path);
		return -1;
	}
	for (size_t i = 0; i < q->n; i++)
		if (q->files[i].state != UQ_DONE && strcmp(q->files[i].path, path) == 0) {
			free(path);
			return 0;
		}
	if (q->n == q->cap) {
		size_t cap = q->cap ? q->cap * 2 : 8;
		struct upq_file *grown = realloc(q->files, cap * sizeof *grown);
		if (!grown) {
			free(path);
			return -1;
		}
		q->files = grown;
		q->cap = cap;
	}
	struct upq_file *f = &q->files[q->n++];
	*f = (struct upq_file){.path = path, .size = (int64_t)sb.st_size};
	return 1;
}

size_t upq_add_text(struct settings_state *st, const char *text, char *err, size_t n) {
	if (n) err[0] = '\0';
	size_t added = 0;
	char *copy = strdup(text);
	char *save = NULL;
	for (char *line = copy ? strtok_r(copy, "\r\n", &save) : NULL; line;
		 line = strtok_r(NULL, "\r\n", &save)) {
		while (*line == ' ' || *line == '\t')
			line++;
		grabit_rstrip(line, strlen(line));
		if (!line[0] || line[0] == '#') continue;
		if (add_path(st, line, err, n) > 0) added++;
	}
	free(copy);
	ui_window_damage(st->win);
	return added;
}

static void added_toast(struct settings_state *st, size_t added, const char *err,
						const char *where) {
	if (added && err[0])
		set_toast(st, "Added %zu file%s; %s", added, added == 1 ? "" : "s", err);
	else if (added)
		set_toast(st, "Added %zu file%s%s", added, added == 1 ? "" : "s", where);
	else if (err[0])
		set_toast(st, "%s", err);
	else
		set_toast(st, "Those files are already in the list");
}

size_t set_upload_drop(struct settings_state *st, const char *uri_list) {
	if (!st->upq) return 0;
	char err[200];
	size_t n = upq_add_text(st, uri_list, err, sizeof err);
	added_toast(st, n, err, "");
	return n;
}

void upq_paste(struct settings_state *st, struct set_row *r) {
	(void)r;
	char *text = clipboard_get_text();
	if (!text || !text[0]) {
		free(text);
		set_toast(st, "The clipboard has no copied files or paths");
		return;
	}
	char err[200];
	size_t n = upq_add_text(st, text, err, sizeof err);
	free(text);
	added_toast(st, n, err, " from the clipboard");
}

void upq_load_preview(struct settings_state *st, struct upq_file *f) {
	if (f->loaded) return;
	f->loaded = true;
	f->mime = mime_for_file(f->path);
	bool media = media_path(f->path) || mime_is_video(f->mime) ||
				 (f->mime && strcmp(f->mime, "image/gif") == 0);
	if (!media && grid_is_image(f->path)) {
		f->thumb = grid_load_fit(f->path, (int)(UPQ_POP_W * 2));
	} else if (media) {
		char *ffmpeg = media_ffmpeg(&st->cfg);
		if (ffmpeg) f->job = media_job_start(ffmpeg, f->path, (int)(UPQ_POP_W * 2));
		free(ffmpeg);
		set_arm_timer(st);
	}
}

static bool previews_pending(const struct set_upq *q) {
	for (size_t i = 0; q && i < q->n; i++)
		if (q->files[i].job) return true;
	return false;
}

void upq_free_file(struct upq_file *f) {
	media_job_end(f->job);
	free(f->path);
	free(f->mime);
	if (f->thumb) cairo_surface_destroy(f->thumb);
}

void upq_remove_at(struct settings_state *st, size_t i) {
	struct set_upq *q = st->upq;
	if (i >= q->n || q->files[i].state == UQ_UPLOADING || q->files[i].state == UQ_WAIT) return;
	upq_free_file(&q->files[i]);
	memmove(&q->files[i], &q->files[i + 1], (q->n - i - 1) * sizeof *q->files);
	q->n--;
	q->pop = SET_NONE;
	ui_window_damage(st->win);
}

void upq_clear_files(struct settings_state *st) {
	struct set_upq *q = st->upq;
	for (size_t i = q->n; i-- > 0;)
		upq_remove_at(st, i);
	q->shown = UPQ_SHOWN;
}

int64_t upq_total(const struct set_upq *q) {
	int64_t t = 0;
	for (size_t i = 0; i < q->n; i++)
		t += q->files[i].size;
	return t;
}

bool upq_busy(const struct set_upq *q) {
	return q && q->pid > 0;
}

bool set_upload_busy(const struct settings_state *st) {
	return upq_busy(st->upq) || previews_pending(st->upq);
}

double upq_progress(const struct set_upq *q) {
	if (q->batch_total <= 0) return 0;
	double p = (double)(q->batch_sent + q->cur_sent) / (double)q->batch_total;
	return p > 1 ? 1 : p;
}

bool upq_finalizing(const struct set_upq *q) {
	return upq_busy(q) && q->cur_total > 0 && q->cur_sent >= q->cur_total;
}

void upq_clear_results(struct set_upq *q) {
	for (size_t i = 0; i < q->n_res; i++)
		free(q->res[i].name);
	free(q->res);
	q->res = NULL;
	q->n_res = 0;
}

void upq_close_results(struct settings_state *st) {
	upq_clear_results(st->upq);
	ui_window_damage(st->win);
}

void upq_copy_all(struct settings_state *st) {
	struct set_upq *q = st->upq;
	struct grabit_buf b = {0};
	for (size_t i = 0; i < q->n_res; i++) {
		if (q->res[i].failed || !q->res[i].url[0]) continue;
		if (b.len) grabit_buf_putc(&b, '\n');
		grabit_buf_puts(&b, q->res[i].url);
	}
	set_copy_text(st, b.data, "links");
	grabit_buf_free(&b);
}
