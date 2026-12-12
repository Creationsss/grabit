// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_CAPTURE_PIXELS_H
#define GRABIT_CAPTURE_PIXELS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum pixels_conv {
	PIX_COPY = 0, // 4 bytes/px, already XRGB/ARGB order
	PIX_SWAP_RB,  // 4 bytes/px, swap R and B (X/ABGR8888)
	PIX_BGR24,	  // 3 bytes/px BGR888, expand to XRGB8888 (swaps R/B)
	PIX_RGB24,	  // 3 bytes/px RGB888, expand to XRGB8888
	PIX_RGB30,	  // 4 bytes/px X/ARGB2101010, narrow to XRGB8888
	PIX_BGR30,	  // 4 bytes/px X/ABGR2101010, narrow to XRGB8888 (swaps R/B)
};

const char *pixels_shm_format_name(uint32_t fmt);

int pixels_conv_src_bpp(enum pixels_conv conv);

bool pixels_accept_format(uint32_t fmt, enum pixels_conv *out_conv);

enum pixels_conv pixels_defer_10bit(enum pixels_conv conv);

uint32_t pixels_resolved_format(uint32_t fmt, enum pixels_conv conv);

struct pixels_fmt_pick {
	uint32_t advertised[16];
	size_t n;
	uint32_t format;
	enum pixels_conv conv;
	bool chosen;
};

void pixels_fmt_offer(struct pixels_fmt_pick *p, uint32_t fmt);

void pixels_copy(void *dst, int32_t dst_stride,
				 const void *src, int32_t src_stride,
				 int32_t w, int32_t h, enum pixels_conv conv, bool y_invert);

void pixels_pack_rgb_row(unsigned char *dst, const uint32_t *line, int w);
void pixels_unpremul_rgba_row(unsigned char *dst, const uint32_t *line, int w);
void pixels_unpremul_argb_row(unsigned char *dst, const uint32_t *line, int w);

struct image;

bool pixels_is_10bit(uint32_t fmt, bool *swap_rb);

void pixels_to_8bit(struct image *img);

int pixels_image_from_buf(struct image *out, const void *map, size_t map_size,
						  int32_t w, int32_t h, int32_t stride, uint32_t fmt,
						  enum pixels_conv conv, bool y_invert);

struct capture_dst;

int pixels_copy_out(struct capture_dst *dst, const char *tag, const void *src,
					int32_t src_stride, int32_t w, int32_t h, uint32_t fmt,
					enum pixels_conv conv, bool y_invert);

void pixels_log_advertised(const char *backend,
						   const uint32_t *advertised, size_t n);

struct wl_shm;
struct wl_buffer;
struct wl_display;

struct pixels_shm_buf {
	struct wl_buffer *buffer;
	void *map;
	size_t map_size;
	bool external;
};

void pixels_shm_buf_destroy(struct pixels_shm_buf *b);

struct pixels_pool {
	struct wl_buffer *buffer;
	void *map;
	size_t map_size;
	int32_t width, height, stride;
	uint32_t format;
	void *backend_priv;
	void (*backend_priv_destroy)(void *priv);
};

void pixels_pool_destroy(struct pixels_pool *p);

int pixels_pool_acquire(struct wl_shm *shm, const char *tag,
						struct pixels_pool *pool,
						int32_t w, int32_t h, int32_t stride, uint32_t format,
						struct pixels_shm_buf *out);

int pixels_wl_wait(struct wl_display *dpy, const int *status);

#endif
