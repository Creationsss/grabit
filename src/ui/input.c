// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/window.h"

#include "ui/pointer.h"
#include "util/util.h"
#include "wl/cursor.h"
#include "wl/wl.h"
#include "wl/xkb.h"

#include <wayland-client.h>

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
					  int32_t fd, uint32_t size) {
	(void)kb;
	struct ui_window *w = data;
	grabit_xkb_keymap_from_fd(w->xkb, format, fd, size, &w->keymap, &w->xkb_state);
}

uint8_t ui_window_mods(const struct ui_window *w) {
	return grabit_xkb_mods(w->xkb_state);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
					 struct wl_surface *surface, struct wl_array *keys) {
	(void)kb;
	(void)serial;
	(void)keys;
	struct ui_window *w = data;
	w->kb_focused = surface == w->surface;
	if (w->kb_focused && w->on_focus_gained) w->on_focus_gained(w);
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
					 struct wl_surface *surface) {
	(void)kb;
	(void)serial;
	(void)surface;
	struct ui_window *w = data;
	if (!w->kb_focused) return;
	w->kb_focused = false;
	w->repeat_key = 0;
	if (w->on_focus_lost) w->on_focus_lost(w);
	ui_window_damage(w);
}

static bool repeatable(xkb_keysym_t sym) {
	switch (sym) {
	case XKB_KEY_Escape:
	case XKB_KEY_Return:
	case XKB_KEY_space:
	case XKB_KEY_Menu:
		return false;
	default:
		return true;
	}
}

static bool inert(xkb_keysym_t sym) {
	return grabit_xkb_is_modifier(sym) ||
		   (sym >= XKB_KEY_dead_grave && sym <= XKB_KEY_dead_longsolidusoverlay) ||
		   sym == XKB_KEY_Mode_switch || sym == XKB_KEY_Num_Lock;
}

static void dispatch_key(struct ui_window *w, uint32_t key) {
	xkb_keysym_t sym = grabit_xkb_unkeypad(xkb_state_key_get_one_sym(w->xkb_state, key + 8));
	if (inert(sym)) return;
	if (w->on_key && w->on_key(w, sym, grabit_xkb_mods(w->xkb_state))) return;
	if (sym == XKB_KEY_Escape) w->closed = true;
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial, uint32_t time,
				   uint32_t key, uint32_t state) {
	(void)kb;
	(void)time;
	(void)serial;
	struct ui_window *w = data;
	if (!w->kb_focused) return;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
		if (key == w->repeat_key) w->repeat_key = 0;
		return;
	}
	if (!w->xkb_state) return;
	w->repeat_key = 0;
	xkb_keysym_t sym = grabit_xkb_unkeypad(xkb_state_key_get_one_sym(w->xkb_state, key + 8));
	if (w->repeat_rate > 0 && repeatable(sym) && !inert(sym) &&
		xkb_keymap_key_repeats(w->keymap, key + 8)) {
		w->repeat_key = key;
		w->repeat_next_ms = grabit_now_ms() + w->repeat_delay;
	}
	dispatch_key(w, key);
}

void ui_window_set_timer(struct ui_window *w, int delay_ms) {
	w->timer_ms = delay_ms < 0 ? 0 : grabit_now_ms() + delay_ms;
}

static int64_t next_deadline(const struct ui_window *w) {
	int64_t next = w->repeat_key ? w->repeat_next_ms : 0;
	if (w->timer_ms && (!next || w->timer_ms < next)) next = w->timer_ms;
	return next;
}

int ui_input_timeout(struct ui_window *w) {
	int64_t next = next_deadline(w);
	if (!next) return -1;
	int64_t left = next - grabit_now_ms();
	if (left < 0) return 0;
	return left > 1000 ? 1000 : (int)left;
}

void ui_input_fire_timers(struct ui_window *w) {
	if (w->closed) return;
	int64_t now = grabit_now_ms();
	if (w->timer_ms && now >= w->timer_ms) {
		w->timer_ms = 0;
		if (w->on_timer) w->on_timer(w);
	}
	if (!w->repeat_key || !w->xkb_state) return;
	if (now < w->repeat_next_ms) return;
	w->repeat_next_ms = now + (w->repeat_rate < 1000 ? 1000 / w->repeat_rate : 1);
	dispatch_key(w, w->repeat_key);
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
						 uint32_t depressed, uint32_t latched, uint32_t locked,
						 uint32_t group) {
	(void)kb;
	(void)serial;
	struct ui_window *w = data;
	if (!w->xkb_state) return;
	xkb_state_update_mask(w->xkb_state, depressed, latched, locked, 0, 0, group);
}

static void kb_repeat_info(void *data, struct wl_keyboard *kb, int32_t rate,
						   int32_t delay) {
	(void)kb;
	struct ui_window *w = data;
	w->repeat_rate = rate > 0 ? rate : 0;
	w->repeat_delay = delay > 0 ? delay : 0;
	if (w->repeat_rate == 0) w->repeat_key = 0;
}

static const struct wl_keyboard_listener keyboard_listener_g = {
	.keymap = kb_keymap,
	.enter = kb_enter,
	.leave = kb_leave,
	.key = kb_key,
	.modifiers = kb_modifiers,
	.repeat_info = kb_repeat_info,
};

void ui_input_attach(struct ui_window *w) {
	if (!w->wls->seat) return;
	if (w->wls->seat_caps & WL_SEAT_CAPABILITY_POINTER) {
		w->pointer = wl_seat_get_pointer(w->wls->seat);
		if (w->pointer) wl_pointer_add_listener(w->pointer, &ui_pointer_listener, w);
		grabit_cursor_set_bind(&w->cursor, w->wls, w->pointer, w->scale120 / 120);
	}
	if (w->wls->seat_caps & WL_SEAT_CAPABILITY_KEYBOARD) {
		w->xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		w->keyboard = wl_seat_get_keyboard(w->wls->seat);
		w->repeat_rate = 25;
		w->repeat_delay = 600;
		if (w->keyboard && w->xkb)
			wl_keyboard_add_listener(w->keyboard, &keyboard_listener_g, w);
	}
}

void ui_input_detach(struct ui_window *w) {
	grabit_cursor_set_finish(&w->cursor);
	if (w->pointer) wl_pointer_release(w->pointer);
	if (w->keyboard) wl_keyboard_release(w->keyboard);
	xkb_state_unref(w->xkb_state);
	xkb_keymap_unref(w->keymap);
	xkb_context_unref(w->xkb);
	w->pointer = NULL;
	w->keyboard = NULL;
	w->xkb_state = NULL;
	w->keymap = NULL;
	w->xkb = NULL;
}
