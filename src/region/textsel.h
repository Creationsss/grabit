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

static inline bool textsel_card_open(const struct ro_textsel *ts) {
	return ts->tr.pid > 0 || ts->translation;
}

static inline uint32_t textsel_luma(uint32_t c) {
	return (((c >> 16) & 0xff) * 77 + ((c >> 8) & 0xff) * 150 + (c & 0xff) * 29) >> 8;
}

static inline bool textsel_part_busy(const struct ro_textsel *ts) {
	return ts->kind != TS_SCAN_FULL && ts->scan.pid > 0;
}

static inline bool textsel_dragging(const struct ro_textsel *ts) {
	return ts->selecting || ts->card_selecting || ts->boxing;
}

static inline int textsel_pos_cmp(struct ts_pos a, struct ts_pos b) {
	if (a.w != b.w) return a.w < b.w ? -1 : 1;
	return a.c < b.c ? -1 : (a.c > b.c ? 1 : 0);
}

static inline bool textsel_has_sel(const struct ro_textsel *ts) {
	return ts->sa.w >= 0 && textsel_pos_cmp(ts->sa, ts->sb) != 0;
}

static inline void textsel_sel_order(const struct ro_textsel *ts, struct ts_pos *lo,
									 struct ts_pos *hi) {
	bool fwd = textsel_pos_cmp(ts->sa, ts->sb) <= 0;
	*lo = fwd ? ts->sa : ts->sb;
	*hi = fwd ? ts->sb : ts->sa;
}

static inline void textsel_span(size_t a, size_t b, size_t *lo, size_t *hi) {
	*lo = a < b ? a : b;
	*hi = a < b ? b : a;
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

bool textsel_card_rect(const struct ro_state *st, struct rect *out);
void textsel_btn_rect(const struct ro_state *st, enum ts_btn b, struct rect *out);
bool textsel_btn_enabled(const struct ro_state *st, enum ts_btn b);
void textsel_card_layout(struct ro_state *st);
void textsel_card_clear(struct ro_textsel *ts);
void textsel_card_clamp(struct ro_state *st);
size_t textsel_card_hit(const struct ro_state *st, int32_t ux, int32_t uy);
int textsel_words_layout(struct ro_textsel *ts);
int textsel_segment(struct ro_state *st);
char *textsel_recheck(const char *bin, const char *lang, cairo_surface_t *gray, const struct grabit_ocr_words *seen,
					  const char *path);
double textsel_char_x(const struct ro_textsel *ts, size_t w, size_t c);

#define TS_CARD_HEAD 34
#define TS_CARD_LINE 20.0

#endif
