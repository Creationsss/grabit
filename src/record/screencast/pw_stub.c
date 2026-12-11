// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "record/screencast/pw.h"

#include <stddef.h>

#ifndef HAVE_PIPEWIRE

bool pw_available(void) {
	return false;
}

struct pw_capture *pw_capture_open(uint32_t node_id, int fps) {
	(void)node_id;
	(void)fps;
	return NULL;
}

void pw_capture_size(const struct pw_capture *c, int32_t *w, int32_t *h,
					 int32_t *stride) {
	(void)c;
	*w = *h = *stride = 0;
}

void pw_capture_bind(struct pw_capture *c, struct buf_pool *pool, struct ring *ring) {
	(void)c;
	(void)pool;
	(void)ring;
}

void pw_capture_set_corner_radius(struct pw_capture *c, int radius) {
	(void)c;
	(void)radius;
}

void pw_capture_set_paused(struct pw_capture *c, bool paused) {
	(void)c;
	(void)paused;
}

bool pw_capture_failed(const struct pw_capture *c) {
	(void)c;
	return true;
}

void pw_capture_close(struct pw_capture *c) {
	(void)c;
}

#endif
