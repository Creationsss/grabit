// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/keys/keybinds.h"

#include "util/log.h"
#include "util/util.h"
#include "wl/cursor.h"
#include "wl/touch.h"
#include "wl/wl.h"
#include "wl/xkb.h"

#include <linux/input-event-codes.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include "region/keys/capture_internal.h"

static void log_added(const struct keybind *b) {
	char one[REGION_KEYBIND_STR * 2];
	region_keybind_format(b, one, sizeof one);
	log_info("  + %s", one);
}

static void gkc_add(struct kc_state *s, const struct keybind *b) {
	if (!region_keybind_list_add(&s->caps, b)) return;
	log_added(b);
	gkc_render(s);
}

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
							uint32_t serial, uint32_t w, uint32_t h) {
	struct kc_state *s = data;
	zwlr_layer_surface_v1_ack_configure(ls, serial);
	if (s->mapped) return;

	s->scale = grabit_output_scale(s->go);
	s->w = (int32_t)w;
	s->h = (int32_t)h;
	if (grabit_shm_argb_buf(s->wls->shm, "grabit-keycapture", s->w * s->scale, s->h * s->scale, &s->buf) != 0)
		return;

	gkc_render(s);
	s->mapped = true;
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
	(void)ls;
	struct kc_state *s = data;
	s->cancelled = true;
	s->done = true;
}

const struct zwlr_layer_surface_v1_listener gkc_layer_listener = {
	.configure = layer_configure,
	.closed = layer_closed,
};

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
					  int32_t fd, uint32_t size) {
	(void)kb;
	struct kc_state *s = data;
	grabit_xkb_keymap_from_fd(s->xkb_ctx, format, fd, size, &s->xkb_keymap, &s->xkb_state);
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
				   uint32_t time, uint32_t key, uint32_t state) {
	(void)kb;
	(void)serial;
	(void)time;
	struct kc_state *s = data;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !s->xkb_state) return;
	xkb_keysym_t sym = grabit_xkb_unkeypad(xkb_state_key_get_one_sym(s->xkb_state, key + 8));
	uint8_t before = s->caps.n;
	switch (region_capture_key(&s->caps, sym, grabit_xkb_mods(s->xkb_state))) {
	case REGION_CAPTURE_CANCEL:
		s->cancelled = true;
		s->done = true;
		break;
	case REGION_CAPTURE_SAVE:
		s->done = true;
		break;
	case REGION_CAPTURE_CHANGED:
		if (s->caps.n > before) log_added(&s->caps.items[s->caps.n - 1]);
		gkc_render(s);
		break;
	case REGION_CAPTURE_IGNORED:
		break;
	}
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
						 uint32_t depressed, uint32_t latched, uint32_t locked,
						 uint32_t group) {
	(void)kb;
	(void)serial;
	struct kc_state *s = data;
	if (s->xkb_state)
		xkb_state_update_mask(s->xkb_state, depressed, latched, locked, 0, 0, group);
}

const struct wl_keyboard_listener gkc_kb_listener = {
	.keymap = kb_keymap,
	.enter = gkb_enter_noop,
	.leave = gkb_leave_noop,
	.key = kb_key,
	.modifiers = kb_modifiers,
	.repeat_info = gkb_repeat_noop,
};

static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
					  struct wl_surface *surf, wl_fixed_t sx, wl_fixed_t sy) {
	(void)surf;
	(void)sx;
	(void)sy;
	struct kc_state *s = data;
	grabit_cursor_show(s->cursor_shape, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT, p, serial,
					   s->cursor_surface, s->cursor, s->scale);
}

static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
					   uint32_t time, uint32_t button, uint32_t state) {
	(void)p;
	(void)serial;
	(void)time;
	struct kc_state *s = data;
	if (state != WL_POINTER_BUTTON_STATE_PRESSED) return;
	if (button == BTN_LEFT) {
		log_debug("watch: left mouse is reserved for draw/select");
		return;
	}
	gkc_add(s, &(struct keybind){.is_button = true, .button = button});
}

const struct wl_pointer_listener gkc_ptr_listener = {
	.enter = ptr_enter,
	.leave = gptr_leave_noop,
	.motion = gptr_motion_noop,
	.button = ptr_button,
	.axis = gptr_axis_noop,
};
