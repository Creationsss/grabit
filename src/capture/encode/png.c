// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "capture/encode/png_hdr.h"
#include "capture/pixels.h"
#include "capture/save.h"

#include "util/log.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <png.h>

static bool gpng_all_opaque(const unsigned char *data, int w, int h, int stride) {
	for (int y = 0; y < h; y++) {
		const uint32_t *line = (const uint32_t *)(data + (size_t)y * (size_t)stride);
		for (int x = 0; x < w; x++)
			if ((line[x] >> 24) != 0xffu) return false;
	}
	return true;
}

int gpng_write(const char *path, const struct gpng_job *j) {
	FILE *f = grabit_open_write("png", path);
	if (!f) return -1;

	unsigned char *row = malloc(j->row_bytes);
	if (!row) {
		log_error("png: oom");
		fclose(f);
		return -1;
	}

	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	png_infop info = png ? png_create_info_struct(png) : NULL;
	if (!png || !info) {
		log_error("png: libpng init failed");
		if (png) png_destroy_write_struct(&png, info ? &info : NULL);
		free(row);
		fclose(f);
		return -1;
	}

	if (setjmp(png_jmpbuf(png))) {
		log_error("png: libpng error writing %s", path);
		png_destroy_write_struct(&png, &info);
		free(row);
		fclose(f);
		return -1;
	}

	png_init_io(png, f);
	png_set_compression_level(png, j->level);
	png_set_filter(png, 0, j->filter);
	png_set_IHDR(png, info, (png_uint_32)j->w, (png_uint_32)j->h, j->depth, j->color,
				 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	if (j->info) j->info(png, info, j->ctx);
	png_write_info(png, info);
	if (j->depth == 16) png_set_swap(png);

	for (int y = 0; y < j->h; y++) {
		j->row(row, y, j->ctx);
		png_write_row(png, row);
	}

	png_write_end(png, NULL);
	png_destroy_write_struct(&png, &info);
	free(row);

	return grabit_close_write(f, "png", path);
}

struct png8_ctx {
	const unsigned char *src;
	int w, stride;
	bool opaque;
};

static void png8_row(void *dst, int y, const void *ctx) {
	const struct png8_ctx *c = ctx;
	const uint32_t *line = (const uint32_t *)(c->src + (size_t)y * (size_t)c->stride);
	if (c->opaque)
		pixels_pack_rgb_row(dst, line, c->w);
	else
		pixels_unpremul_rgba_row(dst, line, c->w);
}

int grabit_save_png_surface(cairo_surface_t *surface, const char *path, int level) {
	if (!path) return -1;
	int w, h, stride;
	const unsigned char *src;
	if (grabit_surface_pixels(surface, "png", &w, &h, &stride, &src) != 0) return -1;

	int lvl = level < 0 ? 0 : (level > 9 ? 9 : level);
	struct png8_ctx c = {src, w, stride, gpng_all_opaque(src, w, h, stride)};
	struct gpng_job j = {
		.w = w,
		.h = h,
		.depth = 8,
		.color = c.opaque ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA,
		.level = lvl,
		.filter = lvl >= 6 ? PNG_ALL_FILTERS : PNG_FILTER_UP,
		.row_bytes = (size_t)w * (c.opaque ? 3 : 4),
		.row = png8_row,
		.ctx = &c,
	};
	return gpng_write(path, &j);
}

cairo_surface_t *grabit_load_png_surface(const char *path, const char *tag) {
	cairo_surface_t *img = cairo_image_surface_create_from_png(path);
	cairo_status_t st = cairo_surface_status(img);
	if (st == CAIRO_STATUS_SUCCESS) return img;
	log_error("%s: load %s: %s", tag, path, cairo_status_to_string(st));
	cairo_surface_destroy(img);
	return NULL;
}
