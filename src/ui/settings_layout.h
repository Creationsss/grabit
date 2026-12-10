// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_LAYOUT_H
#define GRABIT_UI_SETTINGS_LAYOUT_H

#include "ui/settings_internal.h"
#include "ui/settings_view.h"

#include <stddef.h>

#define CTRL_MIN_W 210
#define TEXT_MIN_W 80
#define RESET_GAP 20
#define CTRL_MAX_W 320
#define LABEL_LINE 21.0
#define KEY_LINE 19.0
#define ERROR_ICON_W 18
#define BANNER_H 34
#define TITLE_H 30
#define NOTE_H 22

static inline double ctrl_w(const struct settings_state *st) {
	double w = set_body_w(st) * 0.42;
	if (w < CTRL_MIN_W) w = CTRL_MIN_W;
	if (w > CTRL_MAX_W) w = CTRL_MAX_W;
	double room = set_body_w(st) - SET_BODY_PAD * 2 - TEXT_MIN_W - SET_RESET_W - RESET_GAP;
	if (w > room) w = room < 100 ? 100 : room;
	return w;
}

static inline double ctrl_x(const struct settings_state *st) {
	return set_body_w(st) - SET_BODY_PAD - ctrl_w(st);
}

static inline double text_col_w(const struct settings_state *st) {
	double w = ctrl_x(st) - SET_BODY_PAD - SET_RESET_W - RESET_GAP;
	return w < TEXT_MIN_W ? TEXT_MIN_W : w;
}

static inline double row_text_w(struct settings_state *st, const struct set_row *r) {
	double w = text_col_w(st);
	for (size_t k = SET_ALT_BTNS; k-- > 0;) {
		struct set_rect b;
		if (!set_part_rect(st, r, (enum set_part)(SP_ALT + k), &b)) continue;
		double room = b.x - SET_BODY_PAD - RESET_GAP;
		return room < w ? room : w;
	}
	return w;
}

static inline double error_w(const struct settings_state *st) {
	return text_col_w(st) + ctrl_w(st) - ERROR_ICON_W;
}

static inline double title_y(const struct settings_state *st) {
	return SET_TITLE_Y + (st->banner[0] ? BANNER_H : 0);
}

static inline double rows_top(struct settings_state *st) {
	return title_y(st) + TITLE_H + (set_current_page(st)->note ? NOTE_H : 0) + 8;
}

static inline const char *row_hint(const struct settings_state *st, const struct set_row *r) {
	return st->capture.row == r ? "press keys or right, middle or side mouse buttons; Enter saves, "
								  "Esc cancels, Backspace removes the last"
								: r->hint;
}

static inline double label_y(const struct set_row *r) {
	return r->y + SET_ROW_PAD - 2;
}

#endif
