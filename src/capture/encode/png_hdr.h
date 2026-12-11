// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_CAPTURE_PNG_HDR_H
#define GRABIT_CAPTURE_PNG_HDR_H

#include <stddef.h>
#include <stdint.h>

struct image;
struct png_struct_def;
struct png_info_def;

struct gpng_job {
	int w, h, depth, color, level, filter;
	size_t row_bytes;
	void (*info)(struct png_struct_def *png, struct png_info_def *info, const void *ctx);
	void (*row)(void *dst, int y, const void *ctx);
	const void *ctx;
};

int gpng_write(const char *path, const struct gpng_job *j);

int grabit_save_png_hdr(const struct image *img, int32_t x, int32_t y,
						int32_t w, int32_t h, const char *path, int level);

#endif
