// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "capture/pixels.h"

#include "capture/capture.h"
#include "capture/tonemap.h"
#include "util/log.h"
#include "util/util.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>

#define PIX_NONE (-1)

static const struct {
	uint32_t fmt;
	const char *name;
	int conv;
} FORMATS[] = {
	{WL_SHM_FORMAT_ARGB8888, "ARGB8888", PIX_COPY},
	{WL_SHM_FORMAT_XRGB8888, "XRGB8888", PIX_COPY},
	{WL_SHM_FORMAT_ABGR8888, "ABGR8888", PIX_SWAP_RB},
	{WL_SHM_FORMAT_XBGR8888, "XBGR8888", PIX_SWAP_RB},
	{WL_SHM_FORMAT_RGBA8888, "RGBA8888", PIX_NONE},
	{WL_SHM_FORMAT_RGBX8888, "RGBX8888", PIX_NONE},
	{WL_SHM_FORMAT_BGRA8888, "BGRA8888", PIX_NONE},
	{WL_SHM_FORMAT_BGRX8888, "BGRX8888", PIX_NONE},
	{WL_SHM_FORMAT_RGB565, "RGB565", PIX_NONE},
	{WL_SHM_FORMAT_BGR888, "BGR888", PIX_BGR24},
	{WL_SHM_FORMAT_RGB888, "RGB888", PIX_RGB24},
	{WL_SHM_FORMAT_XRGB2101010, "XRGB2101010", PIX_RGB30},
	{WL_SHM_FORMAT_ARGB2101010, "ARGB2101010", PIX_RGB30},
	{WL_SHM_FORMAT_XBGR2101010, "XBGR2101010", PIX_BGR30},
	{WL_SHM_FORMAT_ABGR2101010, "ABGR2101010", PIX_BGR30},
};

static int format_index(uint32_t f) {
	for (size_t i = 0; i < sizeof FORMATS / sizeof FORMATS[0]; i++)
		if (FORMATS[i].fmt == f) return (int)i;
	return -1;
}

const char *pixels_shm_format_name(uint32_t f) {
	int i = format_index(f);
	return i < 0 ? NULL : FORMATS[i].name;
}

int pixels_conv_src_bpp(enum pixels_conv conv) {
	return (conv == PIX_BGR24 || conv == PIX_RGB24) ? 3 : 4;
}

bool pixels_accept_format(uint32_t fmt, enum pixels_conv *out_conv) {
	int i = format_index(fmt);
	if (i < 0 || FORMATS[i].conv == PIX_NONE) return false;
	*out_conv = (enum pixels_conv)FORMATS[i].conv;
	return true;
}

enum pixels_conv pixels_defer_10bit(enum pixels_conv conv) {
	return (conv == PIX_RGB30 || conv == PIX_BGR30) ? PIX_COPY : conv;
}

uint32_t pixels_resolved_format(uint32_t fmt, enum pixels_conv conv) {
	switch (conv) {
	case PIX_SWAP_RB:
		return fmt == WL_SHM_FORMAT_XBGR8888 ? WL_SHM_FORMAT_XRGB8888
											 : WL_SHM_FORMAT_ARGB8888;
	case PIX_BGR24:
	case PIX_RGB24:
	case PIX_RGB30:
	case PIX_BGR30:
		return WL_SHM_FORMAT_XRGB8888;
	case PIX_COPY:
		break;
	}
	return fmt;
}

static const int CONV_RANK[] = {0, 1, 2, 2, 3, 3};

void pixels_fmt_offer(struct pixels_fmt_pick *p, uint32_t fmt) {
	if (p->n < sizeof p->advertised / sizeof p->advertised[0]) {
		p->advertised[p->n++] = fmt;
	}
	enum pixels_conv conv = PIX_COPY;
	if (!pixels_accept_format(fmt, &conv)) return;
	if (p->chosen && CONV_RANK[conv] >= CONV_RANK[p->conv]) return;
	p->format = fmt;
	p->conv = conv;
	p->chosen = true;
}

void pixels_copy(void *dst, int32_t dst_stride,
				 const void *src, int32_t src_stride,
				 int32_t w, int32_t h, enum pixels_conv conv, bool y_invert) {
	if (conv == PIX_COPY && !y_invert && dst_stride == src_stride &&
		dst_stride == w * 4) {
		memcpy(dst, src, (size_t)dst_stride * (size_t)h);
		return;
	}
	for (int32_t row = 0; row < h; row++) {
		int32_t src_row = y_invert ? (h - 1 - row) : row;
		const uint8_t *sp = (const uint8_t *)src + (size_t)src_row * (size_t)src_stride;
		uint8_t *dp = (uint8_t *)dst + (size_t)row * (size_t)dst_stride;
		switch (conv) {
		case PIX_SWAP_RB: {
			const uint32_t *s32 = (const uint32_t *)sp;
			uint32_t *d32 = (uint32_t *)dp;
			for (int32_t x = 0; x < w; x++) {
				uint32_t p = s32[x];
				d32[x] = (p & 0xff00ff00u) |
						 ((p & 0x00ff0000u) >> 16) |
						 ((p & 0x000000ffu) << 16);
			}
			break;
		}
		case PIX_BGR24: {
			uint32_t *d32 = (uint32_t *)dp;
			for (int32_t x = 0; x < w; x++) {
				const uint8_t *s = sp + (size_t)x * 3;
				d32[x] = 0xff000000u | ((uint32_t)s[0] << 16) |
						 ((uint32_t)s[1] << 8) | (uint32_t)s[2];
			}
			break;
		}
		case PIX_RGB24: {
			uint32_t *d32 = (uint32_t *)dp;
			for (int32_t x = 0; x < w; x++) {
				const uint8_t *s = sp + (size_t)x * 3;
				d32[x] = 0xff000000u | ((uint32_t)s[2] << 16) |
						 ((uint32_t)s[1] << 8) | (uint32_t)s[0];
			}
			break;
		}
		case PIX_RGB30:
		case PIX_BGR30: {
			const uint32_t *s32 = (const uint32_t *)sp;
			uint32_t *d32 = (uint32_t *)dp;
			bool swap = conv == PIX_BGR30;
			for (int32_t x = 0; x < w; x++) {
				uint32_t p = s32[x];
				uint32_t a = (p >> 22) & 0xffu;
				uint32_t b = (p >> 12) & 0xffu;
				uint32_t c = (p >> 2) & 0xffu;
				d32[x] = 0xff000000u | ((swap ? c : a) << 16) | (b << 8) |
						 (swap ? a : c);
			}
			break;
		}
		case PIX_COPY:
			memcpy(dp, sp, (size_t)w * 4);
			break;
		}
	}
}

bool pixels_is_10bit(uint32_t fmt, bool *swap_rb) {
	enum pixels_conv conv = PIX_COPY;
	if (!pixels_accept_format(fmt, &conv)) return false;
	if (conv != PIX_RGB30 && conv != PIX_BGR30) return false;
	if (swap_rb) *swap_rb = conv == PIX_BGR30;
	return true;
}

void pixels_to_8bit(struct image *img) {
	bool swap_rb = false;
	if (!img || !img->bytes || !pixels_is_10bit(img->format, &swap_rb)) return;
	if (grabit_tonemap_10bit(img, swap_rb)) return;
	enum pixels_conv conv = swap_rb ? PIX_BGR30 : PIX_RGB30;
	pixels_copy(img->bytes, img->stride, img->bytes, img->stride, img->width,
				img->height, conv, false);
	img->format = pixels_resolved_format(img->format, conv);
}

int pixels_image_from_buf(struct image *out, const void *map, size_t map_size,
						  int32_t w, int32_t h, int32_t stride, uint32_t fmt,
						  enum pixels_conv conv, bool y_invert) {
	conv = pixels_defer_10bit(conv);
	int32_t dst_stride = pixels_conv_src_bpp(conv) == 3 ? w * 4 : stride;
	size_t dst_size = pixels_conv_src_bpp(conv) == 3 ? (size_t)dst_stride * (size_t)h
													 : map_size;
	out->width = w;
	out->height = h;
	out->stride = dst_stride;
	out->format = pixels_resolved_format(fmt, conv);
	out->bytes = malloc(dst_size);
	if (!out->bytes) return -1;
	pixels_copy(out->bytes, dst_stride, map, stride, w, h, conv, y_invert);
	return 0;
}

int pixels_copy_out(struct capture_dst *dst, const char *tag, const void *src,
					int32_t src_stride, int32_t w, int32_t h, uint32_t fmt,
					enum pixels_conv conv, bool y_invert) {
	int32_t stride = dst->stride > 0 ? dst->stride : w * 4;
	if (w * 4 > stride || (size_t)stride * (size_t)h > dst->size) {
		log_error("%s: frame %dx%d does not fit dst (stride=%d size=%zu)",
				  tag, w, h, stride, dst->size);
		return -1;
	}
	pixels_copy(dst->data, stride, src, src_stride, w, h, conv, y_invert);
	dst->w = w;
	dst->h = h;
	dst->format = pixels_resolved_format(fmt, conv);
	return 0;
}

void pixels_log_advertised(const char *backend,
						   const uint32_t *advertised, size_t n) {
	char saw[512];
	saw[0] = '\0';
	size_t off = 0;
	for (size_t i = 0; i < n; i++) {
		const char *name = pixels_shm_format_name(advertised[i]);
		if (!grabit_join_appendf(saw, sizeof saw, &off, ", ", "%s",
								 name ? name : "unknown"))
			break;
	}
	log_error("%s: compositor advertised no supported shm format (want "
			  "XRGB8888/ARGB8888/XBGR8888/ABGR8888/BGR888/RGB888/"
			  "X-ARGB2101010/X-ABGR2101010, saw %s)",
			  backend, off ? saw : "none");
}

void pixels_pack_rgb_row(unsigned char *dst, const uint32_t *line, int w) {
	for (int x = 0; x < w; x++) {
		uint32_t px = line[x];
		dst[x * 3 + 0] = (unsigned char)((px >> 16) & 0xff);
		dst[x * 3 + 1] = (unsigned char)((px >> 8) & 0xff);
		dst[x * 3 + 2] = (unsigned char)(px & 0xff);
	}
}

static void unpremul(uint32_t px, unsigned char out[4]) {
	unsigned a = (px >> 24) & 0xff;
	unsigned r = (px >> 16) & 0xff;
	unsigned g = (px >> 8) & 0xff;
	unsigned b = px & 0xff;
	if (a == 0) {
		r = g = b = 0;
	} else if (a != 255) {
		r = (r * 255u + a / 2) / a;
		g = (g * 255u + a / 2) / a;
		b = (b * 255u + a / 2) / a;
		if (r > 255) r = 255;
		if (g > 255) g = 255;
		if (b > 255) b = 255;
	}
	out[0] = (unsigned char)a;
	out[1] = (unsigned char)r;
	out[2] = (unsigned char)g;
	out[3] = (unsigned char)b;
}

void pixels_unpremul_rgba_row(unsigned char *dst, const uint32_t *line, int w) {
	for (int x = 0; x < w; x++) {
		unsigned char argb[4];
		unpremul(line[x], argb);
		dst[x * 4 + 0] = argb[1];
		dst[x * 4 + 1] = argb[2];
		dst[x * 4 + 2] = argb[3];
		dst[x * 4 + 3] = argb[0];
	}
}

void pixels_unpremul_argb_row(unsigned char *dst, const uint32_t *line, int w) {
	for (int x = 0; x < w; x++)
		unpremul(line[x], dst + x * 4);
}
