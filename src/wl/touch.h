// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_WL_TOUCH_H
#define GRABIT_WL_TOUCH_H

struct wl_touch;
struct wl_pointer;
struct wl_keyboard;
struct wl_surface;

#include <stdbool.h>
#include <stdint.h>

#include <wayland-util.h>

struct gtouch_slot {
	int32_t id;
	bool active;
};

static inline bool gtouch_claim(struct gtouch_slot *s, int32_t id) {
	if (s->active) return false;
	s->id = id;
	s->active = true;
	return true;
}

static inline bool gtouch_owns(const struct gtouch_slot *s, int32_t id) {
	return s->active && s->id == id;
}

static inline void gtouch_clear(struct gtouch_slot *s) {
	s->active = false;
}

static inline bool gtouch_release(struct gtouch_slot *s, int32_t id) {
	if (!gtouch_owns(s, id)) return false;
	s->active = false;
	return true;
}

static inline bool gtouch_cancel(struct gtouch_slot *s) {
	bool was = s->active;
	s->active = false;
	return was;
}

static inline void gtouch_frame_noop(void *data, struct wl_touch *t) {
	(void)data;
	(void)t;
}

static inline void gptr_axis_noop(void *data, struct wl_pointer *p, uint32_t time, uint32_t axis,
								  wl_fixed_t value) {
	(void)data;
	(void)p;
	(void)time;
	(void)axis;
	(void)value;
}

static inline void gptr_leave_noop(void *data, struct wl_pointer *p, uint32_t serial,
								   struct wl_surface *s) {
	(void)data;
	(void)p;
	(void)serial;
	(void)s;
}

static inline void gptr_motion_noop(void *data, struct wl_pointer *p, uint32_t time,
									wl_fixed_t x, wl_fixed_t y) {
	(void)data;
	(void)p;
	(void)time;
	(void)x;
	(void)y;
}

static inline void gkb_enter_noop(void *data, struct wl_keyboard *kb, uint32_t serial,
								  struct wl_surface *s, struct wl_array *keys) {
	(void)data;
	(void)kb;
	(void)serial;
	(void)s;
	(void)keys;
}

static inline void gkb_leave_noop(void *data, struct wl_keyboard *kb, uint32_t serial,
								  struct wl_surface *s) {
	(void)data;
	(void)kb;
	(void)serial;
	(void)s;
}

static inline void gkb_repeat_noop(void *data, struct wl_keyboard *kb, int32_t rate,
								   int32_t delay) {
	(void)data;
	(void)kb;
	(void)rate;
	(void)delay;
}

#endif
