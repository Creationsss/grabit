// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_TEXTSEL_INTERNAL_H
#define GRABIT_REGION_TEXTSEL_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <cairo/cairo.h>

#include "region/textsel/textsel.h"

#define TS_EXIT_NO_BIN 2
#define TS_EXIT_NO_LANG 3
#define TS_TICK '\x01'
#define TS_CARD_HEAD 34
#define TS_CARD_LINE 20.0
#define TS_CARD_FONT 14.0
#define TS_LABEL_FONT 13.0
#define TS_PAD 8

struct wrap {
	struct ro_textsel *ts;
	size_t cap;
};

struct ts_mark {
	bool on;
	int32_t ax, ay, bx, by;
	struct rect box;
	char *text;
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

static inline const double *textsel_line_xs(const struct ro_textsel *ts, const struct ro_card_line *l) {
	return ts->card_xs + (l->text - ts->card_buf);
}

static inline void textsel_span(size_t a, size_t b, size_t *lo, size_t *hi) {
	*lo = a < b ? a : b;
	*hi = a < b ? b : a;
}

void textsel_close_card(struct ro_textsel *ts);
void textsel_start_scan(struct ro_state *st);
void textsel_start_part(struct ro_state *st, struct rect r, bool grow);
void textsel_translate(struct ro_state *st);
bool textsel_region_busy(const struct ro_state *st);
int textsel_relayout(struct ro_state *st);
void textsel_next_grow(struct ro_state *st);
void textsel_scan_oom(struct ro_textsel *ts);

double textsel_crop_ppl(const struct ro_state *st, struct rect area, double zoom);
cairo_surface_t *textsel_build_crop(const struct ro_state *st);
void textsel_to_gray(cairo_surface_t *s);
double textsel_mem_available(void);
int textsel_scan_launch(struct ro_state *st);
void textsel_scan_cleanup(pid_t pid);

void textsel_rebase_raw(struct ro_state *st, struct rect n);
int textsel_dup_words(const struct grabit_ocr_words *src, struct grabit_ocr_words *dst);
int textsel_splice_part(struct ro_textsel *ts, struct grabit_ocr_words *found);

void textsel_set_note(struct ro_textsel *ts, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void textsel_clear_note(struct ro_textsel *ts);
size_t textsel_word_len(const struct ro_textsel *ts, int32_t w);
char *textsel_sel_text(const struct ro_textsel *ts, bool all_if_none);
struct ts_pos textsel_text_end(const struct ro_textsel *ts);
void textsel_note_status(struct ro_textsel *ts);
void textsel_set_sel(struct ro_textsel *ts, struct ts_pos a, struct ts_pos b);
void textsel_clear_sel(struct ro_textsel *ts);
int32_t textsel_word_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest);
struct ts_pos textsel_pos_at(const struct ro_textsel *ts, int32_t x, int32_t y, bool nearest);
void textsel_mark_sel(const struct ro_textsel *ts, struct ts_mark *m);
void textsel_restore_sel(struct ro_textsel *ts, struct ts_mark *m);

void textsel_update_hover(struct ro_state *st);
bool textsel_in_card(const struct ro_state *st, struct rect *card);

double textsel_label_w(const char *text);
const char *textsel_btn_label(enum ts_btn b);
bool textsel_status_rect(const struct ro_state *st, struct rect *out);
bool textsel_card_stale(const struct ro_state *st);
bool textsel_card_rect(const struct ro_state *st, struct rect *out);
void textsel_btn_rect(const struct ro_state *st, enum ts_btn b, struct rect *out);
bool textsel_btn_enabled(const struct ro_state *st, enum ts_btn b);
void textsel_card_layout(struct ro_state *st);
void textsel_card_clear(struct ro_textsel *ts);
void textsel_card_clamp(struct ro_state *st);
size_t textsel_card_hit(const struct ro_state *st, int32_t ux, int32_t uy);
int textsel_words_layout(struct ro_textsel *ts);
int textsel_wrap_para(struct wrap *wr, cairo_t *cr, size_t start, size_t end, double max);
int textsel_index_lines(struct ro_textsel *ts, cairo_t *cr);
int textsel_segment(struct ro_state *st);
uint32_t textsel_word_ink(const struct ro_state *st, const struct grabit_ocr_word *w);
bool textsel_ink_match(uint32_t a, uint32_t b);
char *textsel_recheck(const char *bin, const char *lang, cairo_surface_t *gray, const struct grabit_ocr_words *seen,
					  const char *path);
double textsel_char_x(const struct ro_textsel *ts, size_t w, size_t c);

#endif
