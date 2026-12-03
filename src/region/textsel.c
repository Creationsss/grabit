// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel.h"

#include "cairo_util.h"
#include "capture/save.h"
#include "clipboard/clipboard.h"
#include "history/history.h"
#include "ocr/words_internal.h"
#include "paths.h"
#include "region/input_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"
#include "wl/xkb.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#define TS_EXIT_NO_BIN 2
#define TS_EXIT_NO_LANG 3
#define TS_DRAG_SLOP 3
#define TS_MAX_SIDE 8000.0
#define TS_PASS_BYTES_PER_PX 80.0
#define TS_PASSES 4
#define TS_SCAN_FILES 3
#define TS_JOBS (TS_PASSES + 1)
#define TS_STEPS (TS_JOBS + 1)
#define TS_TICK '\x01'
#define TS_SEED_PASS 1
#define TS_SYMBOL_CONF 80.0f
#define TS_NO_SYMBOLS 101.0f
#define TS_STRIP_CONF 85.0f
#define TS_PICK_MIN 4
#define TS_PICK_PAD 4
#define TS_HINT_NO_TEXT "No text found; drag over text to recheck"
#define TS_HINT_RECHECK "Drag over text to recheck"
#define TS_KEEP_FRAC 0.9
#define TS_SAME_FRAC 0.5
#define TS_CUT_TOL 1.5
#define TS_PART_ZOOM 1.5

void textsel_init(struct ro_textsel *ts) {
	*ts = (struct ro_textsel){
		.scan = {.fd = -1},
		.tr = {.fd = -1},
		.sa = {-1, 0},
		.sb = {-1, 0},
		.hover = TS_BTN_NONE,
		.hover_seg = -1,
		.pressed = TS_BTN_NONE,
	};
}

static void clear_layout(struct ro_textsel *ts) {
	grabit_ocr_words_free(&ts->words);
	free(ts->boxes);
	free(ts->cx_off);
	free(ts->cx);
	free(ts->segs);
	free(ts->seg_of);
	ts->boxes = NULL;
	ts->cx_off = NULL;
	ts->cx = NULL;
	ts->segs = NULL;
	ts->seg_of = NULL;
	ts->n_segs = 0;
	ts->sa = ts->sb = (struct ts_pos){-1, 0};
	ts->hover_seg = -1;
	ts->selecting = false;
}

static void clear_words(struct ro_textsel *ts) {
	clear_layout(ts);
	grabit_ocr_words_free(&ts->raw);
	ts->have_scan = false;
}

static void close_card(struct ro_textsel *ts) {
	grabit_job_stop(&ts->tr);
	free(ts->translation);
	ts->translation = NULL;
	textsel_card_clear(ts);
	ts->card_selecting = false;
	ts->card_a = ts->card_b = 0;
	ts->card_scroll = 0;
}

static char *scan_png(pid_t pid, size_t k) {
	char name[64];
	snprintf(name, sizeof name, "grabit-ocr-%d-%zu.png", (int)pid, k);
	return paths_temp_file(name);
}

static void remove_scan_files(pid_t pid) {
	for (size_t k = 0; pid > 0 && k <= TS_SCAN_FILES; k++) {
		char *path = scan_png(pid, k);
		if (path) unlink(path);
		free(path);
	}
}

static void stop_scan(struct ro_textsel *ts) {
	pid_t pid = ts->scan.pid;
	grabit_job_stop(&ts->scan);
	remove_scan_files(pid);
}

void textsel_free(struct ro_textsel *ts) {
	stop_scan(ts);
	clear_words(ts);
	close_card(ts);
	free(ts->bin);
	ts->bin = NULL;
}

static double crop_ppl(const struct ro_state *st, struct rect area, double zoom) {
	double ppl = 1.0;
	for (size_t i = 0; i < st->n_outs; i++) {
		const struct ro_output *o = &st->outs[i];
		if (!o->cairo_frozen || o->area.w <= 0 || !rects_overlap(o->area, area)) continue;
		double k = (double)cairo_image_surface_get_width(o->cairo_frozen) / o->area.w;
		if (k > ppl) ppl = k;
	}
	if (ppl < 2.0) ppl = 2.0;
	ppl *= zoom;
	int32_t side = area.w > area.h ? area.w : area.h;
	if (side > 0 && side * ppl > TS_MAX_SIDE) ppl = TS_MAX_SIDE / side;
	return ppl;
}

static cairo_surface_t *build_crop(const struct ro_state *st) {
	struct rect s = st->ts.scan_area;
	double k = st->ts.scan_ppl;
	int w = (int)ceil(s.w * k), h = (int)ceil(s.h * k);
	cairo_surface_t *dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	if (cairo_surface_status(dst) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(dst);
		return NULL;
	}
	cairo_t *cr = cairo_create(dst);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_paint(cr);
	cairo_scale(cr, k, k);
	cairo_translate(cr, -s.x, -s.y);
	for (size_t i = 0; i < st->n_outs; i++) {
		const struct ro_output *o = &st->outs[i];
		if (!o->cairo_frozen || o->area.w <= 0 || o->area.h <= 0 ||
			!rects_overlap(o->area, s))
			continue;
		int iw = cairo_image_surface_get_width(o->cairo_frozen);
		int ih = cairo_image_surface_get_height(o->cairo_frozen);
		if (iw <= 0 || ih <= 0) continue;
		cairo_save(cr);
		cairo_rectangle(cr, o->area.x, o->area.y, o->area.w, o->area.h);
		cairo_clip(cr);
		cairo_translate(cr, o->area.x, o->area.y);
		cairo_scale(cr, (double)o->area.w / iw, (double)o->area.h / ih);
		cairo_set_source_surface(cr, o->cairo_frozen, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
		cairo_paint(cr);
		cairo_restore(cr);
	}
	cairo_destroy(cr);
	cairo_surface_flush(dst);
	return dst;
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

static void to_gray(cairo_surface_t *s) {
	cairo_surface_flush(s);
	unsigned char *d = cairo_image_surface_get_data(s);
	int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
	int stride = cairo_image_surface_get_stride(s);
	for (int y = 0; y < h; y++) {
		uint32_t *row = (uint32_t *)(d + (size_t)y * stride);
		for (int x = 0; x < w; x++) {
			uint32_t px = row[x];
			uint32_t g = textsel_luma(px);
			row[x] = (px & 0xff000000u) | (g << 16) | (g << 8) | g;
		}
	}
	cairo_surface_mark_dirty(s);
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
	char *paths[TS_SCAN_FILES + 1];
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
	char *t = strndup(j->out.data, j->out.len), *out = NULL;
	if (t && grabit_ocr_parse_tsv(t, &w) == 0) {
		out = textsel_recheck(r->bin, r->lang, r->gray, &w, r->paths[TS_SCAN_FILES]);
		grabit_ocr_words_free(&w);
	}
	free(t);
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
	if (k == 1) to_gray(crop);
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

static double mem_available(void) {
	FILE *f = fopen("/proc/meminfo", "r");
	if (f) {
		char line[128];
		unsigned long long kb = 0;
		while (fgets(line, sizeof line, f))
			if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) break;
		fclose(f);
		if (kb) return (double)kb * 1024.0;
	}
	long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);
	return pages > 0 && size > 0 ? (double)pages * (double)size : 0.0;
}

static size_t pass_limit(cairo_surface_t *crop) {
	double px = (double)cairo_image_surface_get_width(crop) * cairo_image_surface_get_height(crop);
	double avail = mem_available();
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
	if (!pass_ok(r, k)) return 0;
	char *t = strndup(r->jobs[k].out.data, r->jobs[k].out.len);
	int rc = t ? grabit_ocr_parse_tsv(t, w) : -1;
	free(t);
	return rc;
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
	for (size_t i = 0; i < w->n && rc == 0; i++) {
		const struct grabit_ocr_word *x = &w->v[i];
		char head[160];
		snprintf(head, sizeof head, "5\t1\t%d\t%d\t%d\t1\t%d\t%d\t%d\t%d\t%.3f\t", x->block, x->par, x->line, x->x,
				 x->y, x->w, x->h, (double)x->conf);
		rc = grabit_buf_puts(&b, head) | grabit_buf_puts(&b, x->text) | grabit_buf_putc(&b, '\n');
	}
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
		r->paths[k] = scan_png(getpid(), k);
		if (!r->paths[k] || strlen(r->paths[k]) >= PATH_MAX) return -1;
		memcpy(scan_files[k], r->paths[k], strlen(r->paths[k]) + 1);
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
	if (!r->bin) {
		int code = 0;
		if (grabit_ocr_find_bin(st->ts.cfg, &r->bin) != GRABIT_OCR_FOUND)
			code = TS_EXIT_NO_BIN;
		else if (grabit_ocr_has_lang(r->bin, r->lang) != 0)
			code = TS_EXIT_NO_LANG;
		if (code) {
			free(r);
			return code;
		}
	}
	init_passes(r->passes, r->bin, r->lang);
	for (size_t k = 0; k < TS_JOBS; k++)
		r->jobs[k] = (struct grabit_job){.fd = -1};
	cairo_surface_t *crop = scan_paths(r) == 0 ? build_crop(st) : NULL;
	int rc = crop ? run_scan(r, crop) : 1;
	struct grabit_ocr_words w = {0};
	if (rc == 0) rc = merge_passes(r, &w) == 0 ? emit_words(fd, r, &w) : 1;
	grabit_ocr_words_free(&w);
	for (size_t k = 0; k <= TS_SCAN_FILES; k++) {
		if (r->paths[k]) unlink(r->paths[k]);
		free(r->paths[k]);
	}
	if (r->gray) cairo_surface_destroy(r->gray);
	free(r);
	return rc;
}

struct tr_arg {
	char *text;
	struct grabit_translate_opts opts;
	const char *target;
};

static int translate_child(int fd, void *arg) {
	struct tr_arg *t = arg;
	char *out = grabit_translate(t->text, t->target, &t->opts);
	if (!out) return 1;
	return grabit_write_all(fd, out, strlen(out)) == 0 ? 0 : 1;
}

static void set_note(struct ro_textsel *ts, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void set_note(struct ro_textsel *ts, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(ts->note, sizeof ts->note, fmt, ap);
	va_end(ap);
}

static void clear_note(struct ro_textsel *ts) {
	ts->note[0] = '\0';
}

static size_t word_len(const struct ro_textsel *ts, int32_t w) {
	return strlen(ts->words.v[w].text);
}

static bool same_seg(const struct ro_textsel *ts, size_t a, size_t b) {
	return ts->seg_of[a] == ts->seg_of[b];
}

static char *span_text(const struct ro_textsel *ts, struct ts_pos lo, struct ts_pos hi) {
	struct grabit_buf b = {0};
	bool emitted = false;
	for (int32_t i = lo.w; i <= hi.w; i++) {
		const char *t = ts->words.v[i].text;
		size_t from = i == lo.w ? lo.c : 0, to = i == hi.w ? hi.c : strlen(t);
		if (to <= from) continue;
		if (emitted && grabit_buf_putc(&b, same_seg(ts, (size_t)i - 1, (size_t)i) ? ' ' : '\n') != 0)
			goto oom;
		if (grabit_buf_putn(&b, t + from, to - from) != 0) goto oom;
		emitted = true;
	}
	if (grabit_buf_putc(&b, '\0') != 0) goto oom;
	return b.data;
oom:
	grabit_buf_free(&b);
	return NULL;
}

static struct ts_pos text_end(const struct ro_textsel *ts) {
	int32_t last = (int32_t)ts->words.n - 1;
	return (struct ts_pos){last, word_len(ts, last)};
}

static char *sel_text(const struct ro_textsel *ts, bool all_if_none) {
	if (!ts->words.n) return NULL;
	if (textsel_has_sel(ts)) {
		struct ts_pos lo, hi;
		textsel_sel_order(ts, &lo, &hi);
		return span_text(ts, lo, hi);
	}
	return all_if_none ? span_text(ts, (struct ts_pos){0, 0}, text_end(ts)) : NULL;
}

static void note_status(struct ro_textsel *ts) {
	char *t = sel_text(ts, false);
	if (t && t[0])
		set_note(ts, "%zu %s selected", grabit_utf8_count(t), grabit_utf8_count(t) == 1 ? "character" : "characters");
	else
		set_note(ts, "%zu %s found", ts->words.n, ts->words.n == 1 ? "word" : "words");
	free(t);
}

static void set_sel(struct ro_textsel *ts, struct ts_pos a, struct ts_pos b) {
	if (textsel_pos_cmp(ts->sa, a) == 0 && textsel_pos_cmp(ts->sb, b) == 0) return;
	ts->sa = a;
	ts->sb = b;
	note_status(ts);
}

static void clear_sel(struct ro_textsel *ts) {
	set_sel(ts, (struct ts_pos){-1, 0}, (struct ts_pos){-1, 0});
}

static void start_scan(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	stop_scan(ts);
	ts->n_grow = 0;
	struct rect n = region_sel_rect(st);
	if (!ts->have_scan || !rect_equal(ts->area, n)) {
		close_card(ts);
		clear_words(ts);
		ts->area = n;
		ts->ppl = crop_ppl(st, n, 1.0);
	}
	ts->scan_area = ts->area;
	ts->scan_ppl = ts->ppl;
	ts->kind = TS_SCAN_FULL;
	if (ts->area.w <= 0 || ts->area.h <= 0) return;
	if (grabit_job_start(&ts->scan, scan_child, st, true) != 0) {
		set_note(ts, "Could not start tesseract");
		return;
	}
	set_note(ts, "Reading text…");
}

static void start_part(struct ro_state *st, struct rect r, bool grow) {
	struct ro_textsel *ts = &st->ts;
	if (r.w < TS_PICK_MIN || r.h < TS_PICK_MIN) return;
	if (ts->scan.pid > 0) {
		set_note(ts, "Still reading, try again in a moment");
		return;
	}
	struct rect grown = r;
	for (size_t i = 0; i < ts->words.n; i++) {
		if (!rects_overlap(ts->boxes[i], r)) continue;
		grown = rect_union(grown, ts->boxes[i]);
		if (grow && ts->seg_of[i] >= 0) grown = rect_union(grown, ts->segs[ts->seg_of[i]]);
	}
	ts->core = rect_intersect(grown, ts->area);
	r = rect_intersect(rect_inflate(grown, TS_PICK_PAD), ts->area);
	if (r.w < TS_PICK_MIN || r.h < TS_PICK_MIN) return;
	double k = grow ? ts->ppl : crop_ppl(st, r, TS_PART_ZOOM);
	if (k < ts->ppl) k = ts->ppl;
	ts->scan_area = r;
	ts->scan_ppl = k;
	ts->kind = grow ? TS_SCAN_GROW : TS_SCAN_PICK;
	if (grabit_job_start(&ts->scan, scan_child, st, true) != 0) {
		ts->kind = TS_SCAN_FULL;
		set_note(ts, "Could not start tesseract");
		return;
	}
	set_note(ts, grow ? "Reading new area…" : "Rechecking area…");
}

static int dup_words(const struct grabit_ocr_words *src, struct grabit_ocr_words *dst);
static int32_t word_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest);

struct sel_mark {
	bool on;
	int32_t ax, ay, bx, by;
	struct rect box;
	char *text;
};

static void pos_point(const struct ro_textsel *ts, struct ts_pos p, bool end, int32_t *x, int32_t *y) {
	struct rect b = ts->boxes[p.w];
	const char *t = ts->words.v[p.w].text;
	size_t len = strlen(t), c = p.c, d = p.c;
	if (end && c > 0)
		c = grabit_utf8_prev(t, c);
	else if (!end && d < len)
		d = grabit_utf8_next(t, len, d);
	double mid = (textsel_char_x(ts, (size_t)p.w, c) + textsel_char_x(ts, (size_t)p.w, d)) / 2;
	*x = b.x + (int32_t)lround(mid);
	*y = b.y + b.h / 2;
}

static struct ts_pos char_pos(const struct ro_textsel *ts, int32_t w, int32_t x, bool end) {
	const char *t = ts->words.v[w].text;
	size_t len = strlen(t);
	double rel = x - ts->boxes[w].x;
	for (size_t c = 0; c < len;) {
		size_t d = grabit_utf8_next(t, len, c);
		if (rel < textsel_char_x(ts, (size_t)w, d) || d >= len) return (struct ts_pos){w, end ? d : c};
		c = d;
	}
	return (struct ts_pos){w, end ? len : 0};
}

static void mark_sel(const struct ro_textsel *ts, struct sel_mark *m) {
	*m = (struct sel_mark){0};
	if (textsel_card_open(ts)) m->text = sel_text(ts, true);
	if (!textsel_has_sel(ts) || !ts->boxes) return;
	struct ts_pos lo, hi;
	textsel_sel_order(ts, &lo, &hi);
	m->on = true;
	m->box = ts->boxes[lo.w];
	for (int32_t i = lo.w + 1; i <= hi.w; i++)
		m->box = rect_union(m->box, ts->boxes[i]);
	pos_point(ts, lo, false, &m->ax, &m->ay);
	pos_point(ts, hi, true, &m->bx, &m->by);
}

static struct ts_pos mark_pos(const struct ro_textsel *ts, const struct sel_mark *m, int32_t x, int32_t y, bool end) {
	int32_t hit = word_at(ts, x, y, false);
	if (hit >= 0) return char_pos(ts, hit, x, end);
	int32_t best = -1, best_d = 0;
	for (size_t i = 0; i < ts->words.n; i++) {
		struct rect b = ts->boxes[i];
		if (y < b.y || y >= b.y + b.h || !rects_overlap(b, m->box)) continue;
		int32_t d = x < b.x ? b.x - x : (x >= b.x + b.w ? x - (b.x + b.w - 1) : 0);
		if (best < 0 || d < best_d) {
			best = (int32_t)i;
			best_d = d;
		}
	}
	if (best >= 0) {
		struct rect b = ts->boxes[best];
		return char_pos(ts, best, i32max(b.x, i32min(x, b.x + b.w - 1)), end);
	}
	for (size_t k = 0; k < ts->words.n; k++) {
		size_t i = end ? ts->words.n - 1 - k : k;
		struct rect b = ts->boxes[i];
		int32_t cy = b.y + b.h / 2;
		if (!rects_overlap(b, m->box)) continue;
		if (end ? cy < y : cy > y) return (struct ts_pos){(int32_t)i, end ? word_len(ts, (int32_t)i) : 0};
	}
	return (struct ts_pos){-1, 0};
}

static void restore_sel(struct ro_textsel *ts, struct sel_mark *m) {
	if (m->on && ts->words.n) {
		struct ts_pos a = mark_pos(ts, m, m->ax, m->ay, false), b = mark_pos(ts, m, m->bx, m->by, true);
		if (a.w >= 0 && b.w >= 0 && textsel_pos_cmp(a, b) != 0) {
			ts->sa = a;
			ts->sb = b;
		}
	}
	if (textsel_card_open(ts)) {
		char *t = sel_text(ts, true);
		bool same = t && m->text && strcmp(t, m->text) == 0;
		free(t);
		if (!same) close_card(ts);
	}
	free(m->text);
	m->text = NULL;
}

static int relayout(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct sel_mark m;
	mark_sel(ts, &m);
	clear_layout(ts);
	int rc = dup_words(&ts->raw, &ts->words);
	if (rc == 0) rc = textsel_segment(st);
	if (rc == 0)
		restore_sel(ts, &m);
	else
		free(m.text);
	return rc;
}

static void rebase_raw(struct ro_state *st, struct rect n) {
	struct ro_textsel *ts = &st->ts;
	struct grabit_ocr_words *raw = &ts->raw;
	double k = crop_ppl(st, n, 1.0), p = ts->ppl;
	size_t kept = 0;
	for (size_t i = 0; i < raw->n; i++) {
		struct grabit_ocr_word w = raw->v[i];
		double x0 = ts->area.x + w.x / p, y0 = ts->area.y + w.y / p;
		double x1 = ts->area.x + (w.x + w.w) / p, y1 = ts->area.y + (w.y + w.h) / p;
		double iw = fmin(x1, n.x + n.w) - fmax(x0, n.x), ih = fmin(y1, n.y + n.h) - fmax(y0, n.y);
		if (iw <= 0 || ih <= 0 || iw * ih < (x1 - x0) * (y1 - y0) * TS_KEEP_FRAC) {
			free(w.text);
			continue;
		}
		w.x = (int32_t)lround((x0 - n.x) * k);
		w.y = (int32_t)lround((y0 - n.y) * k);
		w.w = i32max(1, (int32_t)lround((x1 - n.x) * k) - w.x);
		w.h = i32max(1, (int32_t)lround((y1 - n.y) * k) - w.y);
		raw->v[kept++] = w;
	}
	raw->n = kept;
	ts->area = n;
	ts->ppl = k;
}

static void next_grow(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	while (ts->n_grow && ts->scan.pid <= 0) {
		struct rect r = ts->grow[--ts->n_grow];
		start_part(st, rect_intersect(rect_inflate(r, TS_PICK_PAD), ts->area), true);
	}
}

static void scan_oom(struct ro_textsel *ts) {
	clear_words(ts);
	set_note(ts, "Out of memory");
}

static void refit(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct rect n = region_sel_rect(st), old = ts->area, in = rect_intersect(old, n);
	if (!ts->have_scan || n.w <= 0 || n.h <= 0) {
		start_scan(st);
		return;
	}
	stop_scan(ts);
	ts->kind = TS_SCAN_FULL;
	ts->n_grow = 0;
	rebase_raw(st, n);
	if (relayout(st) != 0) {
		scan_oom(ts);
		return;
	}
	double small = fmin((double)old.w * old.h, (double)n.w * n.h);
	if ((double)in.w * in.h < small * TS_SAME_FRAC) {
		start_scan(st);
		return;
	}
	struct rect s[4] = {
		{n.x, n.y, n.w, in.y - n.y},
		{n.x, in.y + in.h, n.w, n.y + n.h - in.y - in.h},
		{n.x, in.y, in.x - n.x, in.h},
		{in.x + in.w, in.y, n.x + n.w - in.x - in.w, in.h},
	};
	for (size_t i = 0; i < 4; i++)
		if (s[i].w > 0 && s[i].h > 0) ts->grow[ts->n_grow++] = s[i];
	next_grow(st);
	if (ts->scan.pid <= 0) note_status(ts);
}

static bool region_busy(const struct ro_state *st) {
	return st->dragging || region_gesture_active(st);
}

void textsel_tick(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return;
	if (!st->has_selection) {
		textsel_exit(st);
		ginp_refresh_cursor(st);
		region_render_request_redraw_all(st);
		return;
	}
	if (textsel_dragging(ts) || region_busy(st) || rect_equal(ts->area, region_sel_rect(st))) return;
	refit(st);
	region_render_request_redraw_all(st);
}

static int dup_words(const struct grabit_ocr_words *src, struct grabit_ocr_words *dst) {
	*dst = (struct grabit_ocr_words){0};
	if (!src->n) return 0;
	dst->v = calloc(src->n, sizeof *dst->v);
	if (!dst->v) return -1;
	for (; dst->n < src->n; dst->n++) {
		dst->v[dst->n] = src->v[dst->n];
		dst->v[dst->n].text = strdup(src->v[dst->n].text);
		if (!dst->v[dst->n].text) {
			grabit_ocr_words_free(dst);
			return -1;
		}
	}
	return 0;
}

static bool center_in(const struct ro_textsel *ts, const struct grabit_ocr_word *w, struct rect r) {
	double cx = ts->area.x + (w->x + w->w / 2.0) / ts->ppl;
	double cy = ts->area.y + (w->y + w->h / 2.0) / ts->ppl;
	return cx >= r.x && cy >= r.y && cx < r.x + r.w && cy < r.y + r.h;
}

static void to_area(const struct ro_textsel *ts, struct grabit_ocr_word *w) {
	double k = ts->ppl / ts->scan_ppl;
	double ox = (ts->scan_area.x - ts->area.x) * ts->ppl, oy = (ts->scan_area.y - ts->area.y) * ts->ppl;
	int32_t x1 = (int32_t)lround(ox + (w->x + w->w) * k), y1 = (int32_t)lround(oy + (w->y + w->h) * k);
	w->x = (int32_t)lround(ox + w->x * k);
	w->y = (int32_t)lround(oy + w->y * k);
	w->w = x1 - w->x > 1 ? x1 - w->x : 1;
	w->h = y1 - w->y > 1 ? y1 - w->y : 1;
}

static bool cut_by_scan(const struct ro_textsel *ts, const struct grabit_ocr_word *w) {
	struct rect sa = ts->scan_area, a = ts->area;
	double k = ts->ppl, tol = TS_CUT_TOL * k;
	double l = (sa.x - a.x) * k, t = (sa.y - a.y) * k, r = (sa.x + sa.w - a.x) * k, b = (sa.y + sa.h - a.y) * k;
	return (sa.x > a.x && w->x <= l + tol) || (sa.y > a.y && w->y <= t + tol) ||
		   (sa.x + sa.w < a.x + a.w && w->x + w->w >= r - tol) || (sa.y + sa.h < a.y + a.h && w->y + w->h >= b - tol);
}

static size_t insert_at(const struct grabit_ocr_word *v, size_t n, const struct grabit_ocr_word *f, size_t fallback) {
	size_t left = SIZE_MAX, right = SIZE_MAX;
	for (size_t i = 0; i < n; i++) {
		if (!grabit_ocr_beside(&v[i], f)) continue;
		if (v[i].x + v[i].w / 2 < f->x + f->w / 2) {
			if (left == SIZE_MAX || v[i].x > v[left].x) left = i;
		} else if (right == SIZE_MAX || v[i].x < v[right].x) {
			right = i;
		}
	}
	return left != SIZE_MAX ? left + 1 : right != SIZE_MAX ? right
														   : fallback;
}

static int splice_part(struct ro_textsel *ts, struct grabit_ocr_words *found) {
	struct grabit_ocr_words *raw = &ts->raw;
	size_t kept = 0;
	for (size_t i = 0; i < found->n; i++) {
		to_area(ts, &found->v[i]);
		if (center_in(ts, &found->v[i], ts->core) && !cut_by_scan(ts, &found->v[i]))
			found->v[kept++] = found->v[i];
		else
			free(found->v[i].text);
	}
	found->n = kept;
	if (!kept) return 1;
	struct grabit_ocr_word *v = malloc((raw->n + kept) * sizeof *v);
	if (!v) {
		grabit_ocr_words_free(found);
		return -1;
	}
	size_t k = 0, at = SIZE_MAX;
	for (size_t i = 0; i < raw->n; i++) {
		if (!center_in(ts, &raw->v[i], ts->core)) {
			v[k++] = raw->v[i];
			continue;
		}
		if (at == SIZE_MAX) at = k;
		free(raw->v[i].text);
	}
	if (at == SIZE_MAX) {
		at = 0;
		double top = (ts->core.y - ts->area.y) * ts->ppl;
		while (at < k && v[at].y + v[at].h / 2.0 < top)
			at++;
	}
	for (size_t i = 0; i < kept; i++) {
		size_t pos = insert_at(v, k, &found->v[i], at);
		memmove(v + pos + 1, v + pos, (k - pos) * sizeof *v);
		v[pos] = found->v[i];
		k++;
		at = pos + 1;
	}
	free(raw->v);
	raw->v = v;
	raw->n = k;
	free(found->v);
	*found = (struct grabit_ocr_words){0};
	return 0;
}

static void finish_scan(struct ro_state *st, int status, struct grabit_buf *out) {
	struct ro_textsel *ts = &st->ts;
	int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
	if (code == TS_EXIT_NO_BIN) {
		set_note(ts, "Tesseract not installed");
		return;
	}
	if (code == TS_EXIT_NO_LANG) {
		set_note(ts, "No %s data for tesseract", grabit_ocr_lang(ts->cfg));
		return;
	}
	char *head = out->data;
	while (head && *head == TS_TICK)
		head++;
	char *nl = code == 0 && head ? strchr(head, '\n') : NULL;
	struct grabit_ocr_words found;
	if (!nl || grabit_ocr_parse_tsv(nl + 1, &found) != 0) {
		set_note(ts, "OCR failed; details in grabit.log");
		return;
	}
	if (!ts->bin) ts->bin = strndup(head, (size_t)(nl - head));
	enum ts_scan kind = ts->kind;
	ts->kind = TS_SCAN_FULL;
	int rc = kind != TS_SCAN_FULL ? splice_part(ts, &found) : 0;
	if (rc > 0) {
		grabit_ocr_words_free(&found);
		if (kind == TS_SCAN_GROW)
			note_status(ts);
		else
			set_note(ts, "Nothing new found there");
		return;
	}
	if (kind == TS_SCAN_FULL) {
		grabit_ocr_words_free(&ts->raw);
		ts->raw = found;
		ts->have_scan = true;
	}
	if (rc != 0 || relayout(st) != 0) {
		scan_oom(ts);
		return;
	}
	if (ts->words.n == 0) {
		set_note(ts, TS_HINT_NO_TEXT);
		return;
	}
	note_status(ts);
}

static void finish_translate(struct ro_state *st, int status, struct grabit_buf *out) {
	struct ro_textsel *ts = &st->ts;
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !out->data) {
		close_card(ts);
		set_note(ts, "Translate failed; details in grabit.log");
		return;
	}
	ts->translation = out->data;
	*out = (struct grabit_buf){0};
	grabit_utf8_repair(ts->translation);
	textsel_card_layout(st);
	note_status(ts);
}

double textsel_progress(const struct ro_textsel *ts) {
	size_t n = 0;
	while (n < ts->scan.out.len && ts->scan.out.data[n] == TS_TICK)
		n++;
	return (double)(n < TS_STEPS ? n : TS_STEPS) / TS_STEPS;
}

size_t textsel_jobs(struct ro_state *st, struct grabit_job **out) {
	size_t n = 0;
	if (st->ts.scan.fd >= 0) out[n++] = &st->ts.scan;
	if (st->ts.tr.fd >= 0) out[n++] = &st->ts.tr;
	return n;
}

static void update_hover(struct ro_state *st);

void textsel_job_ready(struct ro_state *st, struct grabit_job *j) {
	struct ro_textsel *ts = &st->ts;
	int status;
	pid_t pid = j->pid;
	if (!grabit_job_feed(j, &status)) {
		if (j == &ts->scan) region_render_request_redraw_all(st);
		return;
	}
	struct grabit_buf out = j->out;
	j->out = (struct grabit_buf){0};
	if (j == &ts->scan) {
		remove_scan_files(pid);
		if (!ts->on || !st->has_selection || rect_equal(ts->area, region_sel_rect(st))) {
			finish_scan(st, status, &out);
			if (ts->on) next_grow(st);
		}
	} else {
		finish_translate(st, status, &out);
	}
	grabit_buf_free(&out);
	if (ts->on) update_hover(st);
	ginp_refresh_cursor(st);
	region_render_request_redraw_all(st);
}

void textsel_exit(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return;
	textsel_abort(st);
	textsel_leave(st);
	ts->on = false;
	ts->picking = false;
	close_card(ts);
}

void textsel_toggle(struct ro_state *st) {
	if (st->ts.on) {
		textsel_exit(st);
		return;
	}
	if (!region_editing(st) || region_busy(st)) return;
	if (st->text_input_active) region_commit_text(st);
	if (!ginp_select_bounds_if_empty(st)) return;
	ginp_mode_enter_text_select(st);
	st->ts.on = true;
	bool same = rect_equal(st->ts.area, region_sel_rect(st));
	if (same && st->ts.scan.pid > 0)
		set_note(&st->ts, "Reading text…");
	else if (!same)
		refit(st);
	else if (!st->ts.words.n)
		start_scan(st);
	else
		note_status(&st->ts);
}

static void copy_text(struct ro_state *st, char *text, const char *what, bool translated) {
	struct ro_textsel *ts = &st->ts;
	if (!text || !text[0]) {
		free(text);
		return;
	}
	if (clipboard_set_text(text) != 0) {
		set_note(ts, "Copy failed; details in grabit.log");
	} else {
		set_note(ts, "Copied %s", what);
		history_record_ocr(ts->cfg, text, grabit_ocr_lang(ts->cfg),
						   translated ? ts->tr_target : NULL);
	}
	free(text);
}

static void copy_words(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	char *t = sel_text(ts, true);
	char what[48];
	size_t n = t ? grabit_utf8_count(t) : 0;
	snprintf(what, sizeof what, "%zu %s", n, n == 1 ? "character" : "characters");
	copy_text(st, t, what, false);
}

static bool card_has_sel(const struct ro_textsel *ts) {
	return ts->translation && ts->card_a != ts->card_b;
}

static void copy_card(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	size_t lo, hi;
	textsel_span(ts->card_a, ts->card_b, &lo, &hi);
	copy_text(st, strndup(ts->translation + lo, hi - lo), "translation", true);
}

static void translate(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (ts->tr.pid > 0 || !ts->words.n) return;
	struct tr_arg t = {.text = sel_text(ts, true)};
	if (!t.text) return;
	t.target = grabit_translate_setup(ts->cfg, NULL, &t.opts);
	if (!grabit_translate_available(&t.opts)) {
		free(t.text);
		set_note(ts, "translate-shell not installed");
		return;
	}
	snprintf(ts->tr_target, sizeof ts->tr_target, "%s", t.target);
	close_card(ts);
	int rc = grabit_job_start(&ts->tr, translate_child, &t, true);
	free(t.text);
	if (rc != 0) {
		set_note(ts, "Could not translate");
		return;
	}
	note_status(ts);
}

static enum ts_btn btn_at(const struct ro_state *st, int32_t ux, int32_t uy) {
	for (enum ts_btn b = 0; b < TS_BTN_COUNT; b++) {
		struct rect r;
		textsel_btn_rect(st, b, &r);
		if (r.w > 0 && rect_contains(r, ux, uy) &&
			(b != TS_BTN_CARD_CLOSE || !region_toolbar_contains(st, ux, uy)))
			return b;
	}
	return TS_BTN_NONE;
}

static void dismiss_card(struct ro_textsel *ts) {
	close_card(ts);
	ts->hover = TS_BTN_NONE;
	if (ts->words.n)
		note_status(ts);
	else
		clear_note(ts);
}

static void stop_picking(struct ro_textsel *ts) {
	ts->picking = ts->boxing = false;
	if (ts->scan.pid <= 0 && ts->words.n) note_status(ts);
}

static void press_btn(struct ro_state *st, enum ts_btn b) {
	struct ro_textsel *ts = &st->ts;
	if (b == TS_BTN_TRANSLATE) translate(st);
	if (b == TS_BTN_AREA && ts->picking) {
		stop_picking(ts);
	} else if (b == TS_BTN_AREA) {
		ts->picking = true;
		set_note(ts, TS_HINT_RECHECK);
	}
	if (b == TS_BTN_ALL) {
		ts->picking = false;
		start_scan(st);
	}
	if (b == TS_BTN_CARD_CLOSE) dismiss_card(&st->ts);
}

static int64_t gap2(struct rect r, int32_t x, int32_t y) {
	int64_t dx = x < r.x ? r.x - x : (x >= r.x + r.w ? x - (r.x + r.w - 1) : 0);
	int64_t dy = y < r.y ? r.y - y : (y >= r.y + r.h ? y - (r.y + r.h - 1) : 0);
	return dx * dx + dy * dy * 9;
}

static int32_t word_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest) {
	if (!nearest && !rect_contains(rect_inflate(ts->area, 2), x, y)) return -1;
	int32_t best = -1;
	int64_t best_d = 0;
	for (size_t i = 0; i < ts->words.n; i++) {
		int64_t d = gap2(rect_inflate(ts->boxes[i], 2), x, y);
		if (d == 0) return (int32_t)i;
		if (nearest && (best < 0 || d < best_d)) {
			best = (int32_t)i;
			best_d = d;
		}
	}
	return best;
}

static bool is_word_char(char ch) {
	return ch != ' ' && ch != '\n' && ch != '\r' && ch != '\t';
}

static void card_select_word(struct ro_textsel *ts, size_t at) {
	const char *s = ts->translation;
	size_t n = strlen(s), lo = at, hi = at;
	while (lo > 0 && is_word_char(s[lo - 1]))
		lo--;
	while (hi < n && is_word_char(s[hi]))
		hi++;
	ts->card_a = lo;
	ts->card_b = hi;
}

static struct ts_pos pos_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest) {
	int32_t w = word_at(ts, x, y, nearest);
	if (w < 0) return (struct ts_pos){-1, 0};
	const char *t = ts->words.v[w].text;
	size_t len = strlen(t), best = 0;
	double rel = x - ts->boxes[w].x, best_d = -1;
	for (size_t c = 0; c <= len; c = c < len ? grabit_utf8_next(t, len, c) : len + 1) {
		double d = fabs(textsel_char_x(ts, (size_t)w, c) - rel);
		if (best_d < 0 || d < best_d) {
			best_d = d;
			best = c;
		}
	}
	return (struct ts_pos){w, best};
}

static void select_word(struct ro_textsel *ts, int32_t w) {
	set_sel(ts, (struct ts_pos){w, 0}, (struct ts_pos){w, word_len(ts, w)});
}

static void select_seg(struct ro_textsel *ts, int32_t w) {
	int32_t lo = w, hi = w;
	while (lo > 0 && ts->seg_of[lo - 1] == ts->seg_of[w])
		lo--;
	while ((size_t)hi + 1 < ts->words.n && ts->seg_of[hi + 1] == ts->seg_of[w])
		hi++;
	set_sel(ts, (struct ts_pos){lo, 0}, (struct ts_pos){hi, word_len(ts, hi)});
}

static void click_words(struct ro_state *st, uint32_t time) {
	struct ro_textsel *ts = &st->ts;
	int32_t w = word_at(ts, st->cursor_x, st->cursor_y, false);
	bool near = abs(st->cursor_x - ts->click_x) <= TS_DRAG_SLOP &&
				abs(st->cursor_y - ts->click_y) <= TS_DRAG_SLOP;
	bool chain = w >= 0 && near && ts->last_click && time - ts->last_click < DOUBLE_CLICK_MS;
	ts->click_x = st->cursor_x;
	ts->click_y = st->cursor_y;
	ts->clicks = chain ? (uint8_t)(ts->clicks % 3 + 1) : 1;
	ts->last_click = time;
	if (w < 0 || ts->clicks == 1)
		clear_sel(ts);
	else if (ts->clicks == 2)
		select_word(ts, w);
	else
		select_seg(ts, w);
}

static bool box_mode(const struct ro_textsel *ts) {
	return ts->picking || (!ts->words.n && ts->scan.pid <= 0);
}

static bool in_card(const struct ro_state *st, struct rect *card) {
	return textsel_card_rect(st, card) && rect_contains(*card, st->ui_x, st->ui_y);
}

bool textsel_button(struct ro_state *st, uint32_t time, uint32_t state) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return false;
	if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
		if (ts->pressed != TS_BTN_NONE) {
			enum ts_btn b = ts->pressed;
			ts->pressed = TS_BTN_NONE;
			if (btn_at(st, st->ui_x, st->ui_y) == b) press_btn(st, b);
			if (!textsel_btn_enabled(st, ts->hover)) ts->hover = TS_BTN_NONE;
		} else if (ts->card_selecting) {
			ts->card_selecting = false;
		} else if (ts->boxing) {
			struct rect r = ts->pick;
			stop_picking(ts);
			start_part(st, r, false);
		} else if (ts->selecting) {
			ts->selecting = false;
			if (!ts->moved) click_words(st, time);
		} else {
			return false;
		}
		region_render_request_redraw_all(st);
		return true;
	}
	enum ts_btn b = btn_at(st, st->ui_x, st->ui_y);
	if (b != TS_BTN_NONE) {
		if (textsel_btn_enabled(st, b)) ts->pressed = b;
		region_render_request_redraw_all(st);
		return true;
	}
	if (region_toolbar_contains(st, st->ui_x, st->ui_y)) return false;
	struct rect card;
	if (in_card(st, &card)) {
		if (ts->translation && st->ui_y >= card.y + TS_CARD_HEAD) {
			size_t at = textsel_card_hit(st, st->ui_x, st->ui_y);
			bool dbl = ts->card_click && time - ts->card_click < DOUBLE_CLICK_MS &&
					   ts->card_a == ts->card_b && ts->card_a == at;
			ts->card_click = dbl ? 0 : time;
			if (dbl) {
				card_select_word(ts, at);
			} else {
				ts->card_a = ts->card_b = at;
				ts->card_selecting = true;
			}
		}
		region_render_request_redraw_all(st);
		return true;
	}
	if (region_handle_at(st, st->cursor_x, st->cursor_y) != HANDLE_NONE) return false;
	if (box_mode(ts)) {
		if (!rect_contains(ts->area, st->cursor_x, st->cursor_y)) return true;
		ts->boxing = true;
		ts->press_x = st->cursor_x;
		ts->press_y = st->cursor_y;
		ts->pick = (struct rect){st->cursor_x, st->cursor_y, 0, 0};
		region_render_request_redraw_all(st);
		return true;
	}
	if (!ts->words.n || textsel_part_busy(ts)) return true;
	ts->card_a = ts->card_b = 0;
	ts->selecting = true;
	ts->press_x = st->cursor_x;
	ts->press_y = st->cursor_y;
	ts->moved = st->shift_held && ts->sa.w >= 0;
	if (ts->moved) set_sel(ts, ts->sa, pos_at(ts, st->cursor_x, st->cursor_y, true));
	return true;
}

static void update_hover(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	bool busy = textsel_dragging(ts);
	enum ts_btn b = busy ? TS_BTN_NONE : btn_at(st, st->ui_x, st->ui_y);
	bool other = ts->pressed != TS_BTN_NONE && b != ts->pressed;
	ts->hover = b != TS_BTN_NONE && !other && textsel_btn_enabled(st, b) ? b : TS_BTN_NONE;
	struct rect card;
	bool chrome = b != TS_BTN_NONE || in_card(st, &card) || region_toolbar_contains(st, st->ui_x, st->ui_y);
	int32_t hw = busy || chrome || ts->picking ? -1 : word_at(ts, st->cursor_x, st->cursor_y, false);
	ts->hover_seg = hw >= 0 ? ts->seg_of[hw] : -1;
}

void textsel_motion(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return;
	update_hover(st);
	if (ts->boxing) {
		int32_t x0 = ts->press_x < st->cursor_x ? ts->press_x : st->cursor_x;
		int32_t y0 = ts->press_y < st->cursor_y ? ts->press_y : st->cursor_y;
		struct rect r = {x0, y0, abs(st->cursor_x - ts->press_x), abs(st->cursor_y - ts->press_y)};
		ts->pick = rect_intersect(r, ts->area);
		region_render_request_redraw_all(st);
	} else if (ts->card_selecting) {
		ts->card_b = textsel_card_hit(st, st->ui_x, st->ui_y);
	} else if (ts->selecting) {
		if (!ts->moved && abs(st->cursor_x - ts->press_x) <= TS_DRAG_SLOP &&
			abs(st->cursor_y - ts->press_y) <= TS_DRAG_SLOP)
			return;
		struct ts_pos a = ts->sa;
		if (!ts->moved) {
			ts->moved = true;
			a = pos_at(ts, ts->press_x, ts->press_y, true);
		}
		set_sel(ts, a, pos_at(ts, st->cursor_x, st->cursor_y, true));
	}
}

void textsel_abort(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	ts->selecting = ts->card_selecting = ts->boxing = false;
	ts->pressed = TS_BTN_NONE;
}

void textsel_leave(struct ro_state *st) {
	st->ts.hover = TS_BTN_NONE;
	st->ts.hover_seg = -1;
}

bool textsel_scroll(struct ro_state *st, int32_t steps) {
	struct ro_textsel *ts = &st->ts;
	struct rect card;
	if (!ts->on) return false;
	if (!in_card(st, &card)) return true;
	ts->card_scroll += steps * TS_CARD_LINE * 2;
	textsel_card_clamp(st);
	region_render_request_redraw_all(st);
	return true;
}

bool textsel_key(struct ro_state *st, uint32_t sym, uint8_t mods) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return false;
	if ((mods & KB_MOD_CTRL) && (sym == XKB_KEY_c || sym == XKB_KEY_C || sym == XKB_KEY_Insert)) {
		if (card_has_sel(ts))
			copy_card(st);
		else
			copy_words(st);
		region_render_request_redraw_all(st);
		return true;
	}
	bool dragging = textsel_dragging(ts);
	if (region_key_action(&st->keys, KA_SELECT_ALL, sym, mods)) {
		if (dragging) return true;
		struct rect card;
		if (ts->translation && in_card(st, &card)) {
			ts->card_a = 0;
			ts->card_b = strlen(ts->translation);
		} else if (ts->words.n) {
			set_sel(ts, (struct ts_pos){0, 0}, text_end(ts));
		}
		region_render_request_redraw_all(st);
		return true;
	}
	if (!(mods & KB_MOD_CTRL) && region_key_action(&st->keys, KA_CANCEL, sym, mods)) {
		if (!ts->selecting && !ts->card_selecting) return textsel_cancel(st);
		textsel_abort(st);
		region_render_request_redraw_all(st);
		return true;
	}
	return false;
}

bool textsel_cancel(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return false;
	if (ts->picking || ts->boxing)
		stop_picking(ts);
	else if (textsel_card_open(ts))
		dismiss_card(ts);
	else if (textsel_has_sel(ts))
		clear_sel(ts);
	else
		textsel_exit(st);
	ginp_refresh_cursor(st);
	region_render_request_redraw_all(st);
	return true;
}

int textsel_cursor(const struct ro_state *st) {
	const struct ro_textsel *ts = &st->ts;
	if (!ts->on || region_busy(st)) return -1;
	if (ts->boxing) return RCUR_CROSS;
	if (ts->selecting || ts->card_selecting) return RCUR_TEXT;
	if (ts->hover != TS_BTN_NONE) return RCUR_HAND;
	if (btn_at(st, st->ui_x, st->ui_y) != TS_BTN_NONE) return RCUR_DEFAULT;
	if (region_toolbar_contains(st, st->ui_x, st->ui_y)) return -1;
	struct rect card;
	if (in_card(st, &card))
		return ts->translation && st->ui_y >= card.y + TS_CARD_HEAD ? RCUR_TEXT : RCUR_DEFAULT;
	int h = region_handle_at(st, st->cursor_x, st->cursor_y);
	if (h != HANDLE_NONE) return RCUR_RESIZE0 + h;
	if (box_mode(ts) && rect_contains(ts->area, st->cursor_x, st->cursor_y))
		return RCUR_CROSS;
	return word_at(ts, st->cursor_x, st->cursor_y, false) >= 0 ? RCUR_TEXT : RCUR_DEFAULT;
}
