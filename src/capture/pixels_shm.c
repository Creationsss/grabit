// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "capture/pixels.h"

#include "util/log.h"
#include "util/util.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>

static int pixels_shm_buf_alloc(struct wl_shm *shm, const char *tag,
								int32_t w, int32_t h, int32_t stride, uint32_t format,
								struct pixels_shm_buf *out) {
	memset(out, 0, sizeof *out);
	if (w <= 0 || h <= 0 || stride <= 0) return -1;
	size_t size = (size_t)stride * (size_t)h;

	int fd = grabit_shm_anon(tag, size);
	if (fd < 0) return -1;

	out->map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (out->map == MAP_FAILED) {
		log_error("mmap(%zu): %s", size, strerror(errno));
		close(fd);
		out->map = NULL;
		return -1;
	}
	out->map_size = size;

	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
	out->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride, format);
	wl_shm_pool_destroy(pool);
	close(fd);
	if (!out->buffer) {
		munmap(out->map, size);
		out->map = NULL;
		return -1;
	}
	return 0;
}

void pixels_shm_buf_destroy(struct pixels_shm_buf *b) {
	if (!b) return;
	if (!b->external) {
		if (b->buffer) wl_buffer_destroy(b->buffer);
		if (b->map) munmap(b->map, b->map_size);
	}
	memset(b, 0, sizeof *b);
}

void pixels_pool_destroy(struct pixels_pool *p) {
	if (!p) return;
	if (p->backend_priv && p->backend_priv_destroy)
		p->backend_priv_destroy(p->backend_priv);
	if (p->buffer) wl_buffer_destroy(p->buffer);
	if (p->map) munmap(p->map, p->map_size);
	memset(p, 0, sizeof *p);
}

int pixels_pool_acquire(struct wl_shm *shm, const char *tag,
						struct pixels_pool *pool,
						int32_t w, int32_t h, int32_t stride, uint32_t format,
						struct pixels_shm_buf *out) {
	memset(out, 0, sizeof *out);

	if (pool && pool->buffer &&
		pool->width == w && pool->height == h &&
		pool->stride == stride && pool->format == format) {
		out->buffer = pool->buffer;
		out->map = pool->map;
		out->map_size = pool->map_size;
		out->external = true;
		return 0;
	}

	if (pixels_shm_buf_alloc(shm, tag, w, h, stride, format, out) != 0) return -1;

	if (pool) {
		if (pool->buffer) wl_buffer_destroy(pool->buffer);
		if (pool->map) munmap(pool->map, pool->map_size);
		pool->buffer = out->buffer;
		pool->map = out->map;
		pool->map_size = out->map_size;
		pool->width = w;
		pool->height = h;
		pool->stride = stride;
		pool->format = format;
		out->external = true;
	}
	return 0;
}

int pixels_wl_wait(struct wl_display *dpy, const int *status) {
	while (*status == 0) {
		if (wl_display_dispatch(dpy) < 0) {
			log_error("wl_display_dispatch: lost connection");
			return -1;
		}
	}
	return *status == 1 ? 0 : -1;
}
