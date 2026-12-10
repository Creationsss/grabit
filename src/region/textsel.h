// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_TEXTSEL_H
#define GRABIT_REGION_TEXTSEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo/cairo.h>

#include "ocr/ocr.h"
#include "util/rect.h"
#include "util/util.h"

struct config;
struct ro_state;
struct ro_output;

struct ro_card_line {
	size_t off;
	size_t len;
	const char *text;
};

enum ts_btn {
	TS_BTN_NONE = -1,
	TS_BTN_TRANSLATE,
	TS_BTN_AREA,
	TS_BTN_ALL,
	TS_BTN_CARD_CLOSE,
	TS_BTN_COUNT,
};

#define TEXTSEL_JOBS 2

enum ts_scan {
	TS_SCAN_FULL,
	TS_SCAN_PICK,
	TS_SCAN_GROW,
};

struct ts_pos {
	int32_t w;
	size_t c;
};

struct ro_textsel {
	bool on;
	struct config *cfg;
	char *bin;
	struct grabit_job scan;
	struct grabit_job tr;
	char note[96];
	struct rect area;
	double ppl;
	struct rect scan_area;
	struct rect core;
	double scan_ppl;
	enum ts_scan kind;
	bool have_scan;
	struct rect grow[4];
	size_t n_grow;
	bool picking;
	bool boxing;
	struct rect pick;
	struct grabit_ocr_words raw;
	struct grabit_ocr_words words;
	struct rect *boxes;
	size_t *cx_off;
	double *cx;
	struct rect *segs;
	size_t n_segs;
	int32_t *seg_of;
	struct ts_pos sa;
	struct ts_pos sb;
	uint8_t clicks;
	bool selecting;
	bool moved;
	int32_t press_x;
	int32_t press_y;
	uint32_t last_click;
	int32_t click_x;
	int32_t click_y;
	enum ts_btn hover;
	int32_t hover_seg;
	enum ts_btn pressed;

	char *translation;
	char tr_target[16];
	struct ro_card_line *card_lines;
	size_t card_n;
	char *card_buf;
	double *card_xs;
	size_t card_a;
	size_t card_b;
	bool card_selecting;
	uint32_t card_click;
	double card_scroll;
	int32_t card_wrap_w;
};

static inline bool textsel_dragging(const struct ro_textsel *ts) {
	return ts->selecting || ts->card_selecting || ts->boxing;
}

void textsel_init(struct ro_textsel *ts);
void textsel_free(struct ro_textsel *ts);
void textsel_toggle(struct ro_state *st);
void textsel_exit(struct ro_state *st);
void textsel_tick(struct ro_state *st);
void textsel_job_ready(struct ro_state *st, struct grabit_job *job);

bool textsel_button(struct ro_state *st, uint32_t time, uint32_t state);
void textsel_motion(struct ro_state *st);
void textsel_abort(struct ro_state *st);
bool textsel_scroll(struct ro_state *st, int32_t steps);
void textsel_leave(struct ro_state *st);
double textsel_progress(const struct ro_textsel *ts);
size_t textsel_jobs(struct ro_state *st, struct grabit_job **out);
bool textsel_key(struct ro_state *st, uint32_t sym, uint8_t mods);
bool textsel_cancel(struct ro_state *st);
int textsel_cursor(const struct ro_state *st);

void textsel_render_marks(cairo_t *cr, const struct ro_output *o);
void textsel_render_chrome(cairo_t *cr, const struct ro_output *o);
void textsel_render_toolbar(cairo_t *cr, const struct ro_output *o);

#endif
