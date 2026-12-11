// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "capture/save.h"
#include "region/wlr_state.h"
#include "ui/cairo_util.h"
#include "util/paths.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define TS_PASS_BYTES_PER_PX 80.0
#define TS_PASSES 4
#define TS_SCAN_FILES 3
#define TS_JOBS (TS_PASSES + 1)
#define TS_STEPS (TS_JOBS + 1)
#define TS_SEED_PASS 1
#define TS_SYMBOL_CONF 80.0f
#define TS_NO_SYMBOLS 101.0f
#define TS_STRIP_CONF 85.0f

static char *scan_png(pid_t pid, size_t k) {
	char name[64];
	snprintf(name, sizeof name, "grabit-ocr-%d-%zu.png", (int)pid, k);
	return paths_temp_file(name);
}

void textsel_scan_cleanup(pid_t pid) {
	for (size_t k = 0; pid > 0 && k <= TS_SCAN_FILES; k++) {
		char *path = scan_png(pid, k);
		if (path) unlink(path);
		free(path);
	}
}

struct ocr_pass {
	const char *bin;
	const char *lang;
	const char *path;
	int psm;
	int thresh;
	size_t file;
};

static int pass_child(int fd, void *arg) {
	const struct ocr_pass *p = arg;
	char *tsv = grabit_ocr_run_tsv(p->bin, p->path, p->lang, p->psm, p->thresh);
	if (!tsv) return 1;
	return grabit_write_all(fd, tsv, strlen(tsv)) == 0 ? 0 : 1;
}

static void init_passes(struct ocr_pass *p, const char *bin, const char *lang) {
	static const int spec[TS_PASSES][3] = {{3, 0, 1}, {3, 0, 2}, {3, 1, 1}, {11, 0, 0}};
	for (size_t k = 0; k < TS_PASSES; k++)
		p[k] = (struct ocr_pass){bin, lang, NULL, spec[k][0], spec[k][1], (size_t)spec[k][2]};
}

struct scan_run {
	const char *bin;
	const char *lang;
	struct ocr_pass passes[TS_PASSES];
	struct grabit_job jobs[TS_JOBS];
	int status[TS_JOBS];
	const char *paths[TS_SCAN_FILES + 1];
	cairo_surface_t *gray;
	int fd;
	bool sparse;
	size_t files;
	size_t active;
	size_t limit;
};

static char scan_files[TS_SCAN_FILES + 1][PATH_MAX];

static void on_scan_term(int sig) {
	(void)sig;
	for (size_t k = 0; k <= TS_SCAN_FILES; k++)
		if (scan_files[k][0]) unlink(scan_files[k]);
	kill(0, SIGKILL);
	_exit(1);
}

static void tick(const struct scan_run *r) {
	char c = TS_TICK;
	(void)grabit_write_all(r->fd, &c, 1);
}

static bool pass_ok(const struct scan_run *r, size_t k) {
	return WIFEXITED(r->status[k]) && WEXITSTATUS(r->status[k]) == 0 && r->jobs[k].out.data;
}

static int recheck_child(int fd, void *arg) {
	const struct scan_run *r = arg;
	const struct grabit_job *j = &r->jobs[TS_SEED_PASS];
	struct grabit_ocr_words w;
	char *out = NULL;
	if (grabit_ocr_parse_tsv(j->out.data, &w) == 0) {
		out = textsel_recheck(r->bin, r->lang, r->gray, &w, r->paths[TS_SCAN_FILES]);
		grabit_ocr_words_free(&w);
	}
	int rc = out && grabit_write_all(fd, out, strlen(out)) != 0;
	free(out);
	return rc;
}

static int stop_jobs(struct scan_run *r) {
	for (size_t k = 0; k < TS_JOBS; k++)
		grabit_job_stop(&r->jobs[k]);
	return -1;
}

static int launch_ready(struct scan_run *r) {
	for (size_t k = 0; k < TS_PASSES && r->active < r->limit; k++) {
		if (r->passes[k].path || r->passes[k].file >= r->files) continue;
		r->passes[k].path = r->paths[r->passes[k].file];
		if (grabit_job_start(&r->jobs[k], pass_child, &r->passes[k], false) != 0) return -1;
		r->active++;
	}
	return 0;
}

static void job_done(struct scan_run *r, size_t k) {
	tick(r);
	if (k < TS_PASSES) {
		r->active--;
		if (launch_ready(r) != 0) tick(r);
	}
	if (k != TS_SEED_PASS) return;
	if (!r->gray || !pass_ok(r, k) || grabit_job_start(&r->jobs[TS_PASSES], recheck_child, r, false) != 0) tick(r);
}

static int wait_jobs(struct scan_run *r) {
	for (;;) {
		struct pollfd pfds[TS_JOBS];
		size_t map[TS_JOBS], n = 0;
		for (size_t k = 0; k < TS_JOBS; k++) {
			if (r->jobs[k].fd < 0) continue;
			pfds[n] = (struct pollfd){.fd = r->jobs[k].fd, .events = POLLIN};
			map[n++] = k;
		}
		if (n == 0) return 0;
		if (poll(pfds, n, -1) < 0 && errno != EINTR) return stop_jobs(r);
		for (size_t i = 0; i < n; i++)
			if (pfds[i].revents && grabit_job_feed(&r->jobs[map[i]], &r->status[map[i]])) job_done(r, map[i]);
	}
}

static int write_scan_file(struct scan_run *r, cairo_surface_t *crop, size_t k) {
	if (k == 1) textsel_to_gray(crop);
	if (k == 2) {
		r->gray = grabit_cairo_promote_argb32(crop);
		if (!r->gray) return -1;
		cairo_surface_flush(crop);
		if (grabit_ocr_flatten(cairo_image_surface_get_data(crop), cairo_image_surface_get_width(crop),
							   cairo_image_surface_get_height(crop), cairo_image_surface_get_stride(crop)) == 0)
			cairo_surface_mark_dirty(crop);
	}
	return grabit_save_png_surface(crop, r->paths[k], 1);
}

static size_t pass_limit(cairo_surface_t *crop) {
	double px = (double)cairo_image_surface_get_width(crop) * cairo_image_surface_get_height(crop);
	double avail = textsel_mem_available();
	if (avail <= 0.0 || px <= 0.0) return TS_PASSES;
	double n = avail * 0.75 / (px * TS_PASS_BYTES_PER_PX);
	return n >= TS_PASSES ? TS_PASSES : n < 1.0 ? 1
												: (size_t)n;
}

static int start_passes(struct scan_run *r, cairo_surface_t *crop) {
	r->limit = pass_limit(crop);
	for (size_t f = 0; f < TS_SCAN_FILES; f++) {
		if (write_scan_file(r, crop, f) != 0) return -1;
		r->files = f + 1;
		if (launch_ready(r) != 0) return -1;
	}
	return 0;
}

static int parse_pass(const struct scan_run *r, size_t k, struct grabit_ocr_words *w) {
	*w = (struct grabit_ocr_words){0};
	return pass_ok(r, k) ? grabit_ocr_parse_tsv(r->jobs[k].out.data, w) : 0;
}

static int merge_passes(const struct scan_run *r, struct grabit_ocr_words *out) {
	struct grabit_ocr_words w[TS_JOBS];
	int rc = 0, ok = 0;
	for (size_t k = 0; k < TS_JOBS; k++) {
		if (parse_pass(r, k, &w[k]) != 0) rc = -1;
		ok += k < TS_PASSES && pass_ok(r, k);
	}
	*out = (struct grabit_ocr_words){0};
	if (rc == 0) grabit_ocr_words_vote(w, TS_JOBS);
	struct grabit_ocr_prune opt = {TS_SYMBOL_CONF, 0.0f, ok, true, false};
	struct grabit_ocr_prune strip = {TS_NO_SYMBOLS, TS_STRIP_CONF, ok, true, false};
	for (size_t k = 0; k < TS_JOBS && rc == 0; k++) {
		grabit_ocr_words_prune(&w[k], k < TS_PASSES ? &opt : &strip);
		if (!out->n) {
			grabit_ocr_words_free(out);
			*out = w[k];
			w[k] = (struct grabit_ocr_words){0};
		} else if (grabit_ocr_words_merge(out, &w[k]) != 0) {
			rc = -1;
		}
	}
	for (size_t k = 0; k < TS_JOBS; k++)
		grabit_ocr_words_free(&w[k]);
	opt.lone = false;
	opt.sparse = r->sparse;
	if (rc == 0) grabit_ocr_words_prune(out, &opt);
	if (rc != 0) grabit_ocr_words_free(out);
	return rc;
}

static int emit_words(int fd, const struct scan_run *r, const struct grabit_ocr_words *w) {
	struct grabit_buf b = {0};
	int rc = grabit_buf_puts(&b, r->bin) | grabit_buf_putc(&b, '\n');
	for (size_t i = 0; i < w->n && rc == 0; i++)
		rc = grabit_ocr_word_tsv(&b, &w->v[i]);
	if (rc == 0) rc = grabit_write_all(fd, b.data, b.len);
	grabit_buf_free(&b);
	return rc == 0 ? 0 : 1;
}

static int run_scan(struct scan_run *r, cairo_surface_t *crop) {
	int rc = start_passes(r, crop);
	cairo_surface_destroy(crop);
	if (rc == 0) tick(r);
	rc = rc == 0 ? wait_jobs(r) : stop_jobs(r);
	bool any = false;
	for (size_t k = 0; k < TS_PASSES; k++)
		any |= pass_ok(r, k);
	return rc == 0 && any ? 0 : 1;
}

static int scan_paths(struct scan_run *r) {
	for (size_t k = 0; k <= TS_SCAN_FILES; k++) {
		char *p = scan_png(getpid(), k);
		size_t n = p ? strlen(p) : PATH_MAX;
		if (n < PATH_MAX) memcpy(scan_files[k], p, n + 1);
		free(p);
		if (n >= PATH_MAX) return -1;
		r->paths[k] = scan_files[k];
	}
	return 0;
}

static int scan_child(int fd, void *arg) {
	const struct ro_state *st = arg;
	grabit_quiet_stdio();
	grabit_ignore_signal(SIGPIPE);
	grabit_install_signal_handler(SIGTERM, on_scan_term);
	struct scan_run *r = calloc(1, sizeof *r);
	if (!r) return 1;
	r->bin = st->ts.bin;
	r->lang = grabit_ocr_lang(st->ts.cfg);
	r->fd = fd;
	r->sparse = st->ts.kind == TS_SCAN_PICK;
	int code = 0;
	if (!r->bin)
		code = grabit_ocr_find_bin(st->ts.cfg, &r->bin) != GRABIT_OCR_FOUND ? TS_EXIT_NO_BIN
			   : grabit_ocr_has_lang(r->bin, r->lang) != 0					? TS_EXIT_NO_LANG
																			: 0;
	if (code) {
		free(r);
		return code;
	}
	init_passes(r->passes, r->bin, r->lang);
	for (size_t k = 0; k < TS_JOBS; k++)
		r->jobs[k] = (struct grabit_job){.fd = -1};
	cairo_surface_t *crop = scan_paths(r) == 0 ? textsel_build_crop(st) : NULL;
	int rc = crop ? run_scan(r, crop) : 1;
	struct grabit_ocr_words w = {0};
	if (rc == 0) rc = merge_passes(r, &w) == 0 ? emit_words(fd, r, &w) : 1;
	grabit_ocr_words_free(&w);
	for (size_t k = 0; k <= TS_SCAN_FILES; k++)
		if (r->paths[k]) unlink(r->paths[k]);
	if (r->gray) cairo_surface_destroy(r->gray);
	free(r);
	return rc;
}

int textsel_scan_launch(struct ro_state *st) {
	return grabit_job_start(&st->ts.scan, scan_child, st, true);
}

double textsel_progress(const struct ro_textsel *ts) {
	size_t n = 0;
	while (n < ts->scan.out.len && ts->scan.out.data[n] == TS_TICK)
		n++;
	return (double)(n < TS_STEPS ? n : TS_STEPS) / TS_STEPS;
}
