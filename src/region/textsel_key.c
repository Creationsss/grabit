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

#include <xkbcommon/xkbcommon.h>

static void copy_text(struct ro_state *st, char *text, const char *what, bool translated) {
	struct ro_textsel *ts = &st->ts;
	if (!text || !text[0]) {
		free(text);
		return;
	}
	if (clipboard_set_text(text) != 0) {
		textsel_set_note(ts, "Copy failed; details in grabit.log");
	} else {
		textsel_set_note(ts, "Copied %s", what);
		history_record_ocr(ts->cfg, text, grabit_ocr_lang(ts->cfg),
						   translated ? ts->tr_target : NULL);
	}
	free(text);
}

static void copy_words(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	char *t = textsel_sel_text(ts, true);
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
		if (ts->translation && textsel_in_card(st, &card)) {
			ts->card_a = 0;
			ts->card_b = strlen(ts->translation);
		} else if (ts->words.n) {
			textsel_set_sel(ts, (struct ts_pos){0, 0}, textsel_text_end(ts));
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
