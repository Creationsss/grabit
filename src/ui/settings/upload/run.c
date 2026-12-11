// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "ui/settings/grid/grid.h"
#include "ui/window.h"
#include "upload/upload.h"
#include "util/util.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool poll_previews(struct set_upq *q) {
	bool got = false;
	for (size_t i = 0; q && i < q->n; i++) {
		struct upq_file *f = &q->files[i];
		if (!f->job || !media_job_take(f->job, &f->thumb)) continue;
		media_job_end(f->job);
		f->job = NULL;
		got = true;
	}
	return got;
}

static void close_fd(int *fd) {
	if (*fd >= 0) close(*fd);
	*fd = -1;
}

static void drop_overlay(struct set_upq *q) {
	if (q->overlay) unlink(q->overlay);
	free(q->overlay);
	q->overlay = NULL;
}

static int nonblock_pipe(int fds[2]) {
	if (pipe2(fds, O_CLOEXEC) != 0) return -1;
	fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
	return 0;
}

static pid_t spawn_upload(struct settings_state *st, const char *file, int *out_fd, int *prog_fd) {
	char flag[80];
	snprintf(flag, sizeof flag, "--%s", st->upq->service);
	char *env = NULL;
	const char *old = getenv("GRABIT_CONFIG");
	if (st->upq->overlay)
		grabit_xasprintf(&env, "%s%s%s", old && old[0] ? old : "", old && old[0] ? ":" : "",
						 st->upq->overlay);
	int out[2] = {-1, -1}, prog[2] = {-1, -1};
	pid_t pid = -1;
	if (nonblock_pipe(out) == 0 && nonblock_pipe(prog) == 0 &&
		fcntl(prog[1], F_SETFL, fcntl(prog[1], F_GETFL) | O_NONBLOCK) == 0) {
		struct set_spawn opt = {.env = env, .out_fd = out[1], .prog_fd = prog[1]};
		pid = set_spawn_self(st, &opt, (const char *const[]){"-f", file, flag, NULL});
	}
	free(env);
	for (int i = 0; i < 2; i++)
		if (i == 1 || pid < 0) {
			close_fd(&prog[i]);
			close_fd(&out[i]);
		}
	if (pid < 0) return -1;
	*out_fd = out[0];
	*prog_fd = prog[0];
	return pid;
}

static void finish_batch(struct settings_state *st) {
	struct set_upq *q = st->upq;
	drop_overlay(q);
	size_t kept = 0;
	for (size_t i = 0; i < q->n; i++) {
		if (q->files[i].state == UQ_DONE)
			upq_free_file(&q->files[i]);
		else
			q->files[kept++] = q->files[i];
	}
	q->n = kept;
	q->pop = SET_NONE;
	q->batch_total = q->batch_sent = q->cur_sent = q->cur_total = 0;
	if (q->failed == 0)
		set_toast(st, "Uploaded %zu file%s", q->done, q->done == 1 ? "" : "s");
	else if (q->done == 0)
		set_toast(st, "The upload failed; details in grabit.log");
	else
		set_toast(st, "Uploaded %zu, %zu failed; details in grabit.log", q->done, q->failed);
}

static void next(struct settings_state *st) {
	struct set_upq *q = st->upq;
	for (size_t i = 0; i < q->n; i++) {
		if (q->files[i].state != UQ_WAIT) continue;
		int out = -1, prog = -1;
		pid_t pid = spawn_upload(st, q->files[i].path, &out, &prog);
		if (pid < 0) {
			q->files[i].state = UQ_FAILED;
			q->failed++;
			continue;
		}
		q->files[i].state = UQ_UPLOADING;
		q->pid = pid;
		q->out_fd = out;
		q->prog_fd = prog;
		q->cur = i;
		q->out_len = q->prog_len = 0;
		q->cur_sent = 0;
		q->cur_total = q->files[i].size;
		set_arm_timer(st);
		return;
	}
	finish_batch(st);
}

void upq_start(struct settings_state *st) {
	struct set_upq *q = st->upq;
	if (upq_busy(q)) return;
	size_t todo = 0;
	for (size_t i = 0; i < q->n; i++)
		todo += q->files[i].state == UQ_READY || q->files[i].state == UQ_FAILED;
	if (todo == 0) {
		set_toast(st, "Add files first: drop them here, paste them, or type a path");
		return;
	}
	struct set_row *s = set_find_row(st, UPQ_SERVICE_KEY);
	if (!s || !set_service_ready(st, set_effective(st, s), "Pick a service under Options first",
								 " on the Uploads page"))
		return;
	snprintf(q->service, sizeof q->service, "%s", set_effective(st, s));
	char *overlay = set_upload_overlay(q, todo);
	if (!overlay) {
		set_toast(st, "Could not write the options for this upload");
		return;
	}
	q->overlay = overlay[0] ? overlay : NULL;
	if (!overlay[0]) free(overlay);
	upq_clear_results(q);
	q->done = q->failed = 0;
	q->batch_total = q->batch_sent = 0;
	q->speed = 0;
	q->sample_ms = grabit_now_ms();
	q->sample_bytes = 0;
	q->pop = SET_NONE;
	for (size_t i = 0; i < q->n; i++)
		if (q->files[i].state == UQ_READY || q->files[i].state == UQ_FAILED) {
			q->files[i].state = UQ_WAIT;
			q->batch_total += q->files[i].size;
		}
	if (q->batch_total <= 0) q->batch_total = 1;
	next(st);
	ui_window_damage(st->win);
}

static void drain(int fd, char *buf, size_t cap, size_t *len) {
	while (fd >= 0 && *len + 1 < cap) {
		ssize_t got = read(fd, buf + *len, cap - 1 - *len);
		if (got <= 0) break;
		*len += (size_t)got;
	}
	buf[*len] = '\0';
}

static bool read_progress(struct set_upq *q) {
	bool got = false;
	char chunk[4096];
	ssize_t n;
	while (q->prog_fd >= 0 && (n = read(q->prog_fd, chunk, sizeof chunk)) > 0) {
		for (ssize_t k = 0; k < n; k++) {
			if (chunk[k] != '\n') {
				if (q->prog_len + 1 < sizeof q->prog) q->prog[q->prog_len++] = chunk[k];
				continue;
			}
			q->prog[q->prog_len] = '\0';
			long long sent = 0, total = 0;
			if (sscanf(q->prog, "%lld %lld", &sent, &total) == 2 && total > 0) {
				q->cur_sent = sent;
				q->cur_total = total;
				got = true;
			}
			q->prog_len = 0;
		}
	}
	if (!got) return false;
	int64_t now = grabit_now_ms(), bytes = q->batch_sent + q->cur_sent;
	if (now - q->sample_ms >= 250) {
		double inst = (double)(bytes - q->sample_bytes) * 1000.0 / (double)(now - q->sample_ms);
		q->speed = q->speed > 0 ? q->speed * 0.6 + inst * 0.4 : inst;
		q->sample_ms = now;
		q->sample_bytes = bytes;
	}
	return true;
}

static void take_url(struct upq_result *res, const char *out) {
	for (const char *p = out; *p;) {
		size_t len = strcspn(p, "\n");
		if (strncmp(p, "http", 4) == 0) {
			snprintf(res->url, sizeof res->url, "%.*s", (int)len, p);
			return;
		}
		p += len;
		if (*p) p++;
	}
}

static void add_result(struct set_upq *q, const struct upq_file *f, bool ok) {
	struct upq_result *grown = realloc(q->res, (q->n_res + 1) * sizeof *grown);
	if (!grown) return;
	q->res = grown;
	struct upq_result *res = &q->res[q->n_res++];
	*res = (struct upq_result){.name = strdup(grabit_basename(f->path)), .failed = !ok};
	if (ok) take_url(res, q->out);
}

bool set_upload_poll(struct settings_state *st) {
	struct set_upq *q = st->upq;
	bool got = poll_previews(q);
	if (!upq_busy(q)) return got;
	drain(q->out_fd, q->out, sizeof q->out, &q->out_len);
	bool moved = read_progress(q);
	int rc = set_reap(&q->pid);
	if (rc < 0) return moved || got;
	drain(q->out_fd, q->out, sizeof q->out, &q->out_len);
	bool ok = rc == 1;
	close_fd(&q->out_fd);
	close_fd(&q->prog_fd);
	if (q->cur < q->n) {
		struct upq_file *f = &q->files[q->cur];
		f->state = ok ? UQ_DONE : UQ_FAILED;
		add_result(q, f, ok);
		q->batch_sent += f->size;
		q->cur_sent = 0;
		*(ok ? &q->done : &q->failed) += 1;
	}
	next(st);
	return true;
}

void set_upload_free(struct settings_state *st) {
	struct set_upq *q = st->upq;
	if (!q) return;
	close_fd(&q->out_fd);
	close_fd(&q->prog_fd);
	drop_overlay(q);
	for (size_t i = 0; i < q->n; i++)
		upq_free_file(&q->files[i]);
	free(q->files);
	upq_clear_results(q);
	free(q->opts);
	free(q);
	st->upq = NULL;
}
