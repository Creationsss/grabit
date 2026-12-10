// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "clipboard/clipboard.h"
#include "history/history.h"
#include "region/input_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"
#include "wl/xkb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#define TS_DRAG_SLOP 3
#define TS_HINT_RECHECK "Drag over text to recheck"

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
	textsel_close_card(ts);
	ts->hover = TS_BTN_NONE;
	if (ts->words.n)
		textsel_note_status(ts);
	else
		textsel_clear_note(ts);
}

static void stop_picking(struct ro_textsel *ts) {
	ts->picking = ts->boxing = false;
	if (ts->scan.pid <= 0 && ts->words.n) textsel_note_status(ts);
}

static void press_btn(struct ro_state *st, enum ts_btn b) {
	struct ro_textsel *ts = &st->ts;
	if (b == TS_BTN_TRANSLATE) textsel_translate(st);
	if (b == TS_BTN_AREA && ts->picking) {
		stop_picking(ts);
	} else if (b == TS_BTN_AREA) {
		ts->picking = true;
		textsel_set_note(ts, TS_HINT_RECHECK);
	}
	if (b == TS_BTN_ALL) {
		ts->picking = false;
		textsel_start_scan(st);
	}
	if (b == TS_BTN_CARD_CLOSE) dismiss_card(&st->ts);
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

static void select_word(struct ro_textsel *ts, int32_t w) {
	textsel_set_sel(ts, (struct ts_pos){w, 0}, (struct ts_pos){w, textsel_word_len(ts, w)});
}

static void select_seg(struct ro_textsel *ts, int32_t w) {
	int32_t lo = w, hi = w;
	while (lo > 0 && ts->seg_of[lo - 1] == ts->seg_of[w])
		lo--;
	while ((size_t)hi + 1 < ts->words.n && ts->seg_of[hi + 1] == ts->seg_of[w])
		hi++;
	textsel_set_sel(ts, (struct ts_pos){lo, 0}, (struct ts_pos){hi, textsel_word_len(ts, hi)});
}

static void click_words(struct ro_state *st, uint32_t time) {
	struct ro_textsel *ts = &st->ts;
	int32_t w = textsel_word_at(ts, st->cursor_x, st->cursor_y, false);
	bool near = abs(st->cursor_x - ts->click_x) <= TS_DRAG_SLOP &&
				abs(st->cursor_y - ts->click_y) <= TS_DRAG_SLOP;
	bool chain = w >= 0 && near && ts->last_click && time - ts->last_click < UI_DOUBLE_CLICK_MS;
	ts->click_x = st->cursor_x;
	ts->click_y = st->cursor_y;
	ts->clicks = chain ? (uint8_t)(ts->clicks % 3 + 1) : 1;
	ts->last_click = time;
	if (w < 0 || ts->clicks == 1)
		textsel_clear_sel(ts);
	else if (ts->clicks == 2)
		select_word(ts, w);
	else
		select_seg(ts, w);
}

static bool box_mode(const struct ro_textsel *ts) {
	return ts->picking || (!ts->words.n && ts->scan.pid <= 0);
}

bool textsel_in_card(const struct ro_state *st, struct rect *card) {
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
			textsel_start_part(st, r, false);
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
	if (textsel_in_card(st, &card)) {
		if (ts->translation && st->ui_y >= card.y + TS_CARD_HEAD) {
			size_t at = textsel_card_hit(st, st->ui_x, st->ui_y);
			bool dbl = ts->card_click && time - ts->card_click < UI_DOUBLE_CLICK_MS &&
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
	if (ts->moved) textsel_set_sel(ts, ts->sa, textsel_pos_at(ts, st->cursor_x, st->cursor_y, true));
	return true;
}

void textsel_update_hover(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	bool busy = textsel_dragging(ts);
	enum ts_btn b = busy ? TS_BTN_NONE : btn_at(st, st->ui_x, st->ui_y);
	bool other = ts->pressed != TS_BTN_NONE && b != ts->pressed;
	ts->hover = b != TS_BTN_NONE && !other && textsel_btn_enabled(st, b) ? b : TS_BTN_NONE;
	struct rect card;
	bool chrome = b != TS_BTN_NONE || textsel_in_card(st, &card) || region_toolbar_contains(st, st->ui_x, st->ui_y);
	int32_t hw = busy || chrome || ts->picking ? -1 : textsel_word_at(ts, st->cursor_x, st->cursor_y, false);
	ts->hover_seg = hw >= 0 ? ts->seg_of[hw] : -1;
}

void textsel_motion(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return;
	textsel_update_hover(st);
	if (ts->boxing) {
		ts->pick = rect_intersect(rect_from_corners(ts->press_x, ts->press_y, st->cursor_x, st->cursor_y), ts->area);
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
			a = textsel_pos_at(ts, ts->press_x, ts->press_y, true);
		}
		textsel_set_sel(ts, a, textsel_pos_at(ts, st->cursor_x, st->cursor_y, true));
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
	if (!textsel_in_card(st, &card)) return true;
	ts->card_scroll += steps * TS_CARD_LINE * 2;
	textsel_card_clamp(st);
	region_render_request_redraw_all(st);
	return true;
}

bool textsel_cancel(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (!ts->on) return false;
	if (ts->picking || ts->boxing)
		stop_picking(ts);
	else if (textsel_card_open(ts))
		dismiss_card(ts);
	else if (textsel_has_sel(ts))
		textsel_clear_sel(ts);
	else
		textsel_exit(st);
	ginp_refresh_cursor(st);
	region_render_request_redraw_all(st);
	return true;
}

int textsel_cursor(const struct ro_state *st) {
	const struct ro_textsel *ts = &st->ts;
	if (!ts->on || textsel_region_busy(st)) return -1;
	if (ts->boxing) return RCUR_CROSS;
	if (ts->selecting || ts->card_selecting) return RCUR_TEXT;
	if (ts->hover != TS_BTN_NONE) return RCUR_HAND;
	if (btn_at(st, st->ui_x, st->ui_y) != TS_BTN_NONE) return RCUR_DEFAULT;
	if (region_toolbar_contains(st, st->ui_x, st->ui_y)) return -1;
	struct rect card;
	if (textsel_in_card(st, &card))
		return ts->translation && st->ui_y >= card.y + TS_CARD_HEAD ? RCUR_TEXT : RCUR_DEFAULT;
	int h = region_handle_at(st, st->cursor_x, st->cursor_y);
	if (h != HANDLE_NONE) return RCUR_RESIZE0 + h;
	if (box_mode(ts) && rect_contains(ts->area, st->cursor_x, st->cursor_y))
		return RCUR_CROSS;
	return textsel_word_at(ts, st->cursor_x, st->cursor_y, false) >= 0 ? RCUR_TEXT : RCUR_DEFAULT;
}
