// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "clipboard/clipboard.h"
#include "region/annotate/annotate.h"
#include "region/input/state.h"
#include "region/keys/keybinds.h"
#include "region/toolbar/internal.h"
#include "util/util.h"
#include "wl/cursor.h"
#include "wl/wl.h"
#include "wl/xkb.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "region/input/internal.h"
#include "region/window_internal.h"

static void keyboard_keymap(void *data, struct wl_keyboard *kb,
							uint32_t format, int32_t fd, uint32_t size) {
	(void)kb;
	struct ro_state *st = data;
	grabit_xkb_keymap_from_fd(st->xkb_ctx, format, fd, size, &st->xkb_keymap, &st->xkb_state);
}

static void keyboard_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
						   struct wl_surface *surface) {
	(void)kb;
	(void)serial;
	(void)surface;
	struct ro_state *st = data;
	if (st->cleanup) return;
	st->ctrl_held = false;
	st->shift_held = false;
	region_nudge_disarm(st);
	region_undo_disarm(st);
	if (st->magnifier_held) {
		st->magnifier_held = false;
		region_render_request_redraw_all(st);
	}
}

static void keyboard_key(void *data, struct wl_keyboard *kb, uint32_t serial,
						 uint32_t time, uint32_t key, uint32_t state) {
	(void)kb;
	(void)serial;
	(void)time;
	struct ro_state *st = data;
	if (st->cleanup || !st->xkb_state) return;
	xkb_keysym_t sym = grabit_xkb_unkeypad(xkb_state_key_get_one_sym(st->xkb_state, key + 8));
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
		if (region_action_matches_sym(&st->keys, KA_UNDO, sym))
			region_undo_disarm(st);
		uint32_t dir = 0;
		if (region_action_matches_sym(&st->keys, KA_NUDGE_LEFT, sym)) dir |= NUDGE_LEFT;
		if (region_action_matches_sym(&st->keys, KA_NUDGE_RIGHT, sym)) dir |= NUDGE_RIGHT;
		if (region_action_matches_sym(&st->keys, KA_NUDGE_UP, sym)) dir |= NUDGE_UP;
		if (region_action_matches_sym(&st->keys, KA_NUDGE_DOWN, sym)) dir |= NUDGE_DOWN;
		if (dir) region_nudge_release(st, dir);
		if (st->magnifier_held &&
			region_action_matches_sym(&st->keys, KA_MAGNIFIER, sym)) {
			st->magnifier_held = false;
			region_render_request_redraw_all(st);
		}
		return;
	}

	st->resizing_anno = false;

	if (st->text_input_active) {
		ginp_handle_text_input(st, sym, key);
		region_render_request_redraw_all(st);
		return;
	}

	if (st->color_input_active) {
		if (sym == XKB_KEY_Escape || sym == XKB_KEY_Return) {
			uint32_t parsed = 0;
			if (sym == XKB_KEY_Return && grabit_parse_hex_color(st->color_input_buf, &parsed))
				region_apply_color(st, parsed, true);
			st->color_input_active = false;
			st->color_input_len = 0;
		} else if (sym == XKB_KEY_BackSpace) {
			if (st->color_input_len > 0) {
				st->color_input_len--;
				st->color_input_buf[st->color_input_len] = '\0';
			}
		} else {
			char buf[8];
			int n = xkb_state_key_get_utf8(st->xkb_state, key + 8, buf, sizeof buf);
			if (n == 1 && grabit_hex_nybble(buf[0]) >= 0 && st->color_input_len < 6) {
				char c = buf[0];
				st->color_input_buf[st->color_input_len++] = (char)((c >= 'a' && c <= 'f') ? c - 32 : c);
				st->color_input_buf[st->color_input_len] = '\0';
			}
		}
		region_render_request_redraw_all(st);
		return;
	}

	if (region_action_matches_sym(&st->keys, KA_MAGNIFIER, sym)) {
		if (!st->magnifier_held) {
			st->magnifier_held = true;
			region_render_request_redraw_all(st);
		}
		return;
	}

	uint8_t mods = grabit_xkb_mods(st->xkb_state);

	if (!region_drag_active(st) && textsel_key(st, sym, mods)) {
		if (!grabit_xkb_is_modifier(sym)) st->discard_armed = false;
		return;
	}
	if (region_key_action(&st->keys, KA_CANCEL, sym, mods)) {
		if (!ginp_region_abort_active(st)) ginp_request_cancel(st);
		region_render_request_redraw_all(st);
		return;
	}
	if (st->discard_armed && !grabit_xkb_is_modifier(sym)) {
		st->discard_armed = false;
		region_render_request_redraw_all(st);
	}

	if (st->win) {
		double z = region_view_zoom(st);
		if (region_key_action(&st->keys, KA_ZOOM_IN, sym, mods)) {
			region_window_zoom_to(st, z * RWIN_ZOOM_STEP, st->ui_x, st->ui_y);
			return;
		}
		if (region_key_action(&st->keys, KA_ZOOM_OUT, sym, mods)) {
			region_window_zoom_to(st, z / RWIN_ZOOM_STEP, st->ui_x, st->ui_y);
			return;
		}
		if (region_key_action(&st->keys, KA_ZOOM_FIT, sym, mods)) {
			region_window_fit(st);
			return;
		}
		if (region_key_action(&st->keys, KA_ZOOM_ACTUAL, sym, mods)) {
			region_window_zoom_to(st, 1.0, st->ui_x, st->ui_y);
			return;
		}
	} else if (region_editing(st) && !region_drag_active(st) &&
			   region_key_action(&st->keys, KA_POP_OUT, sym, mods) &&
			   region_key_tool(&st->keys, sym, mods) < 0) {
		ginp_popout(st);
		return;
	}
	if (region_editing(st) && !region_drag_active(st) &&
		region_key_action(&st->keys, KA_TEXT_SELECT, sym, mods) &&
		region_key_tool(&st->keys, sym, mods) < 0) {
		textsel_toggle(st);
		ginp_refresh_cursor(st);
		region_render_request_redraw_all(st);
		return;
	}
	if (region_key_action(&st->keys, KA_CONFIRM, sym, mods)) {
		if (region_drag_active(st)) return;
		ginp_region_do_confirm(st);
		return;
	}
	if (region_key_action(&st->keys, KA_SELECT_ALL, sym, mods)) {
		if (region_drag_active(st) || st->n_outs == 0) return;
		struct rect mon = st->bounds;
		if (!st->win)
			grabit_output_rect(st->cursor_on ? st->cursor_on->go : st->outs[0].go, &mon);
		region_undo_begin(st);
		region_set_sel(st, mon);
		st->has_selection = true;
		region_snap_set_hover(st, -1);
		st->dragging = false;
		region_undo_commit(st);
		ginp_lock_or_finish(st);
		region_render_request_redraw_all(st);
		return;
	}

	if (st->region_locked && st->has_selection && !region_drag_active(st)) {
		uint32_t dir = ginp_region_nudge_for_key(st, sym, mods);
		if (dir) {
			region_nudge_press(st, dir);
			region_render_request_redraw_all(st);
			return;
		}
	}

	if (!region_editing(st)) return;

	if (region_drag_active(st)) return;

	if (region_key_action(&st->keys, KA_DELETE, sym, mods)) {
		if (region_has_selection(st)) {
			region_delete_selected(st);
			region_render_request_redraw_all(st);
		}
		return;
	}

	if (region_key_action(&st->keys, KA_REDO, sym, mods)) {
		region_redo_pop(st);
		region_render_request_redraw_all(st);
		return;
	}

	if (region_key_action(&st->keys, KA_UNDO, sym, mods)) {
		region_undo_pop(st);
		region_undo_arm(st);
		region_render_request_redraw_all(st);
		return;
	}

	if (region_key_action(&st->keys, KA_EDIT_MODE, sym, mods)) {
		ginp_mode_enter_anno_edit(st);
		ginp_refresh_cursor(st);
		region_render_request_redraw_all(st);
		return;
	}

	if (region_key_action(&st->keys, KA_REGION_MODE, sym, mods)) {
		ginp_mode_enter_region(st);
		ginp_refresh_cursor(st);
		region_render_request_redraw_all(st);
		return;
	}

	int32_t pick = region_key_tool(&st->keys, sym, mods);
	if (pick >= 0 && pick < TOOL_COUNT) {
		const struct tool_group *g = toolbar_group_of_tool((enum tool_kind)pick);
		if (g && (enum tool_kind)pick == g->tools[0] &&
			toolbar_group_of_tool(st->current_tool) == g) {
			int idx = 0;
			while (idx < g->n && g->tools[idx] != st->current_tool)
				idx++;
			pick = g->tools[(idx + 1) % g->n];
		}
		ginp_mode_select_tool(st, (enum tool_kind)pick);
		ginp_refresh_cursor(st);
		region_render_request_redraw_all(st);
	}
}

static void keyboard_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
							   uint32_t mods_depressed, uint32_t mods_latched,
							   uint32_t mods_locked, uint32_t group) {
	(void)kb;
	(void)serial;
	struct ro_state *st = data;
	if (st->cleanup || !st->xkb_state) return;
	xkb_state_update_mask(st->xkb_state, mods_depressed, mods_latched, mods_locked, 0, 0, group);
	st->shift_held = xkb_state_mod_name_is_active(st->xkb_state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
	st->ctrl_held = xkb_state_mod_name_is_active(st->xkb_state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
	ginp_refresh_cursor(st);
}

static const struct wl_keyboard_listener keyboard_listener_g = {
	.keymap = keyboard_keymap,
	.enter = gkb_enter_noop,
	.leave = keyboard_leave,
	.key = keyboard_key,
	.modifiers = keyboard_modifiers,
	.repeat_info = gkb_repeat_noop,
};

void region_input_attach(struct ro_state *st) {
	if (st->pointer) wl_pointer_add_listener(st->pointer, &ginp_pointer_listener_g, st);
	if (st->touch) wl_touch_add_listener(st->touch, &ginp_touch_listener_g, st);
	wl_keyboard_add_listener(st->keyboard, &keyboard_listener_g, st);
}
