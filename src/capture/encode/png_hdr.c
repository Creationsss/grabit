// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "capture/encode/png_hdr.h"

#include "capture/capture.h"
#include "capture/pixels.h"
#include "util/log.h"
#include "util/util.h"
#include "wl/color.h"

#include <stdint.h>

#include <png.h>

#define CICP_MATRIX_IDENTITY 0
#define HDR_MAX_PNG_LEVEL 6

static uint16_t up10(uint32_t v) {
	return (uint16_t)((v << 6) | (v >> 4));
}

struct hdr_ctx {
	const struct image *img;
	int32_t x, y, w;
	bool swap_rb;
};

static void pack_row(void *out, int row_y, const void *ctx) {
	const struct hdr_ctx *h = ctx;
	uint16_t *dst = out;
	const unsigned char *src = h->img->bytes;
	const uint32_t *line = (const uint32_t *)(src + (size_t)(h->y + row_y) * (size_t)h->img->stride);
	line += h->x;
	bool swap_rb = h->swap_rb;
	for (int x = 0; x < h->w; x++) {
		uint32_t p = line[x];
		uint32_t a = (p >> 20) & 0x3ffu;
		uint32_t b = (p >> 10) & 0x3ffu;
		uint32_t c = p & 0x3ffu;
		dst[x * 3 + 0] = up10(swap_rb ? c : a);
		dst[x * 3 + 1] = up10(b);
		dst[x * 3 + 2] = up10(swap_rb ? a : c);
	}
}

#ifdef HAVE_PNG_HDR
static double xy(int32_t v) {
	return (double)v / 1000000.0;
}
#endif

static void apply_metadata(png_structp png, png_infop info, const void *ctx) {
	const struct image *img = ((const struct hdr_ctx *)ctx)->img;
	if (!img->have_color) return;
	const struct grabit_colorimetry *c = &img->color;
#ifndef HAVE_PNG_HDR
	(void)png;
	(void)info;
	(void)c;
	log_debug("png: libpng has no cICP/mDCV/cLLI; writing without hdr metadata");
#else

	if (c->cicp_primaries != GRABIT_CICP_UNKNOWN &&
		c->cicp_transfer != GRABIT_CICP_UNKNOWN) {
		png_set_cICP(png, info, (png_byte)c->cicp_primaries,
					 (png_byte)c->cicp_transfer, CICP_MATRIX_IDENTITY, 1);
	} else {
		log_debug("png: no cICP for primaries=%d transfer=%d", c->cicp_primaries,
				  c->cicp_transfer);
	}

	if (c->have_target) {
		png_set_mDCV(png, info, xy(c->target.w.x), xy(c->target.w.y),
					 xy(c->target.r.x), xy(c->target.r.y), xy(c->target.g.x),
					 xy(c->target.g.y), xy(c->target.b.x), xy(c->target.b.y),
					 (double)c->target_max_lum,
					 (double)c->target_min_lum / 10000.0);
	}

	if (c->max_cll || c->max_fall)
		png_set_cLLI(png, info, (double)c->max_cll, (double)c->max_fall);
#endif
}

int grabit_save_png_hdr(const struct image *img, int32_t x, int32_t y,
						int32_t w, int32_t h, const char *path, int level) {
	bool swap_rb = false;
	if (!img || !path || !img->bytes) return -1;
	if (!pixels_is_10bit(img->format, &swap_rb)) return -1;
	if (x < 0 || y < 0 || w <= 0 || h <= 0) return -1;
	if (x + w > img->width || y + h > img->height) return -1;
	if (w > GRABIT_MAX_PIXEL_SIDE || h > GRABIT_MAX_PIXEL_SIDE) {
		log_error("png: %dx%d exceeds the maximum image size", w, h);
		return -1;
	}

	int lvl = level < 0 ? 0 : (level > HDR_MAX_PNG_LEVEL ? HDR_MAX_PNG_LEVEL : level);
	if (level > HDR_MAX_PNG_LEVEL)
		log_debug("png: capping level %d to %d for 16-bit output", level,
				  HDR_MAX_PNG_LEVEL);

	struct hdr_ctx c = {img, x, y, w, swap_rb};
	struct gpng_job j = {
		.w = w,
		.h = h,
		.depth = 16,
		.color = PNG_COLOR_TYPE_RGB,
		.level = lvl,
		.filter = PNG_FILTER_NONE,
		.row_bytes = (size_t)w * 3 * sizeof(uint16_t),
		.info = apply_metadata,
		.row = pack_row,
		.ctx = &c,
	};
	return gpng_write(path, &j);
}
