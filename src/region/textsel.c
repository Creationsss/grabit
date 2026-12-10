// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "region/input_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#define TS_PICK_MIN 4
#define TS_PICK_PAD 4
#define TS_SAME_FRAC 0.5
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

void textsel_close_card(struct ro_textsel *ts) {
	grabit_job_stop(&ts->tr);
	free(ts->translation);
	ts->translation = NULL;
	textsel_card_clear(ts);
	ts->card_selecting = false;
	ts->card_a = ts->card_b = 0;
	ts->card_scroll = 0;
}

static void stop_scan(struct ro_textsel *ts) {
	pid_t pid = ts->scan.pid;
	grabit_job_stop(&ts->scan);
	textsel_scan_cleanup(pid);
}

void textsel_free(struct ro_textsel *ts) {
	stop_scan(ts);
	clear_words(ts);
	textsel_close_card(ts);
	free(ts->bin);
	ts->bin = NULL;
}

void textsel_start_scan(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	stop_scan(ts);
	ts->n_grow = 0;
	struct rect n = region_sel_rect(st);
	if (!ts->have_scan || !rect_equal(ts->area, n)) {
		textsel_close_card(ts);
		clear_words(ts);
		ts->area = n;
		ts->ppl = textsel_crop_ppl(st, n, 1.0);
	}
	ts->scan_area = ts->area;
	ts->scan_ppl = ts->ppl;
	ts->kind = TS_SCAN_FULL;
	if (ts->area.w <= 0 || ts->area.h <= 0) return;
	if (textsel_scan_launch(st) != 0) {
		textsel_set_note(ts, "Could not start tesseract");
		return;
	}
	textsel_set_note(ts, "Reading text…");
}

void textsel_start_part(struct ro_state *st, struct rect r, bool grow) {
	struct ro_textsel *ts = &st->ts;
	if (r.w < TS_PICK_MIN || r.h < TS_PICK_MIN) return;
	if (ts->scan.pid > 0) {
		textsel_set_note(ts, "Still reading, try again in a moment");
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
	double k = grow ? ts->ppl : textsel_crop_ppl(st, r, TS_PART_ZOOM);
	if (k < ts->ppl) k = ts->ppl;
	ts->scan_area = r;
	ts->scan_ppl = k;
	ts->kind = grow ? TS_SCAN_GROW : TS_SCAN_PICK;
	if (textsel_scan_launch(st) != 0) {
		ts->kind = TS_SCAN_FULL;
		textsel_set_note(ts, "Could not start tesseract");
		return;
	}
	textsel_set_note(ts, grow ? "Reading new area…" : "Rechecking area…");
}

int textsel_relayout(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct ts_mark m;
	textsel_mark_sel(ts, &m);
	clear_layout(ts);
	int rc = textsel_dup_words(&ts->raw, &ts->words);
	if (rc == 0) rc = textsel_segment(st);
	if (rc == 0)
		textsel_restore_sel(ts, &m);
	else
		free(m.text);
	return rc;
}

void textsel_next_grow(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	while (ts->n_grow && ts->scan.pid <= 0) {
		struct rect r = ts->grow[--ts->n_grow];
		textsel_start_part(st, rect_intersect(rect_inflate(r, TS_PICK_PAD), ts->area), true);
	}
}

void textsel_scan_oom(struct ro_textsel *ts) {
	clear_words(ts);
	textsel_set_note(ts, "Out of memory");
}

static void refit(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	struct rect n = region_sel_rect(st), old = ts->area, in = rect_intersect(old, n);
	if (!ts->have_scan || n.w <= 0 || n.h <= 0) {
		textsel_start_scan(st);
		return;
	}
	stop_scan(ts);
	ts->kind = TS_SCAN_FULL;
	ts->n_grow = 0;
	textsel_rebase_raw(st, n);
	if (textsel_relayout(st) != 0) {
		textsel_scan_oom(ts);
		return;
	}
	double small = fmin((double)old.w * old.h, (double)n.w * n.h);
	if ((double)in.w * in.h < small * TS_SAME_FRAC) {
		textsel_start_scan(st);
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
	textsel_next_grow(st);
	if (ts->scan.pid <= 0) textsel_note_status(ts);
}

bool textsel_region_busy(const struct ro_state *st) {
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
	if (textsel_dragging(ts) || textsel_region_busy(st) || rect_equal(ts->area, region_sel_rect(st))) return;
	refit(st);
	region_render_request_redraw_all(st);
}

void textsel_exit(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return;
	textsel_abort(st);
	textsel_leave(st);
	ts->on = false;
	ts->picking = false;
	textsel_close_card(ts);
}

void textsel_toggle(struct ro_state *st) {
	if (st->ts.on) {
		textsel_exit(st);
		return;
	}
	if (!region_editing(st) || textsel_region_busy(st)) return;
	if (st->text_input_active) region_commit_text(st);
	if (!ginp_select_bounds_if_empty(st)) return;
	ginp_mode_enter_text_select(st);
	st->ts.on = true;
	bool same = rect_equal(st->ts.area, region_sel_rect(st));
	if (same && st->ts.scan.pid > 0)
		textsel_set_note(&st->ts, "Reading text…");
	else if (!same)
		refit(st);
	else if (!st->ts.words.n)
		textsel_start_scan(st);
	else
		textsel_note_status(&st->ts);
}
