// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "clipboard/clipboard.h"
#include "region/wlr_input_state.h"
#include "util/util.h"
#include "wl/xkb.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <xkbcommon/xkbcommon.h>

#include "region/input_internal.h"

static void text_erase(struct ro_state *st, size_t from, size_t to) {
	if (to <= from) return;
	memmove(st->text_buf + from, st->text_buf + to, st->text_len - to);
	st->text_len -= to - from;
	st->text_buf[st->text_len] = '\0';
	st->text_caret = from;
}

static void text_insert(struct ro_state *st, const char *add, size_t n) {
	if (n == 0 || st->text_len + n + 1 > sizeof st->text_buf) return;
	memmove(st->text_buf + st->text_caret + n, st->text_buf + st->text_caret,
			st->text_len - st->text_caret);
	memcpy(st->text_buf + st->text_caret, add, n);
	st->text_len += n;
	st->text_caret += n;
	st->text_buf[st->text_len] = '\0';
}

static void text_paste(struct ro_state *st) {
	char *clip = clipboard_get_text();
	if (!clip) return;
	size_t n = grabit_text_one_line(clip, sizeof st->text_buf - 1 - st->text_len);
	text_insert(st, clip, n);
	free(clip);
}

void ginp_handle_text_input(struct ro_state *st, xkb_keysym_t sym, uint32_t key) {
	if (st->text_caret > st->text_len) st->text_caret = st->text_len;
	if ((sym == XKB_KEY_v || sym == XKB_KEY_V) && (grabit_xkb_mods(st->xkb_state) & KB_MOD_CTRL))
		text_paste(st);
	else if (sym == XKB_KEY_BackSpace)
		text_erase(st, grabit_utf8_prev(st->text_buf, st->text_caret), st->text_caret);
	else if (sym == XKB_KEY_Delete)
		text_erase(st, st->text_caret, grabit_utf8_next(st->text_buf, st->text_len, st->text_caret));
	else if (sym == XKB_KEY_Left)
		st->text_caret = grabit_utf8_prev(st->text_buf, st->text_caret);
	else if (sym == XKB_KEY_Right)
		st->text_caret = grabit_utf8_next(st->text_buf, st->text_len, st->text_caret);
	else if (sym == XKB_KEY_Home)
		st->text_caret = 0;
	else if (sym == XKB_KEY_End)
		st->text_caret = st->text_len;
	else if (sym == XKB_KEY_Return)
		region_commit_text(st);
	else if (sym == XKB_KEY_Escape)
		region_text_cancel(st);
	else {
		char buf[8];
		int n = xkb_state_key_get_utf8(st->xkb_state, key + 8, buf, sizeof buf);
		if (n > 0 && (unsigned char)buf[0] >= 0x20) text_insert(st, buf, (size_t)n);
	}
}
