// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/icons/icons.h"
#include "ui/icons/internal.h"

#include "util/paths.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "vendor/nanosvg/nanosvg.h"
#include "vendor/nanosvg/nanosvgrast.h"

struct icon_src {
	NSVGimage *svg;
	cairo_surface_t *png;
};

static bool src_load(const char *path, struct icon_src *src) {
	*src = (struct icon_src){0};
	switch (icon_kind(path)) {
	case ICON_SVG:
		src->svg = nsvgParseFromFile(path, "px", 96.0f);
		return src->svg != NULL;
	case ICON_PNG:
		src->png = cairo_image_surface_create_from_png(path);
		if (cairo_surface_status(src->png) == CAIRO_STATUS_SUCCESS) return true;
		cairo_surface_destroy(src->png);
		src->png = NULL;
		return false;
	case ICON_NONE:
		break;
	}
	return false;
}

static void src_free(struct icon_src *src) {
	if (src->svg) nsvgDelete(src->svg);
	if (src->png) cairo_surface_destroy(src->png);
	*src = (struct icon_src){0};
}

static cairo_surface_t *draw_svg(NSVGimage *img, int px) {
	cairo_surface_t *out = NULL;
	float big = img->width > img->height ? img->width : img->height;
	NSVGrasterizer *rast = big > 0 ? nsvgCreateRasterizer() : NULL;
	unsigned char *rgba = rast ? malloc((size_t)px * (size_t)px * 4) : NULL;
	if (rgba) {
		float scale = (float)px / big;
		float tx = ((float)px - img->width * scale) / 2.0f;
		float ty = ((float)px - img->height * scale) / 2.0f;
		nsvgRasterize(rast, img, tx, ty, scale, rgba, px, px, px * 4);
		out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
		if (cairo_surface_status(out) == CAIRO_STATUS_SUCCESS) {
			cairo_surface_flush(out);
			unsigned char *dst = cairo_image_surface_get_data(out);
			int stride = cairo_image_surface_get_stride(out);
			for (int y = 0; y < px; y++) {
				uint32_t *row = (uint32_t *)(void *)(dst + (size_t)y * (size_t)stride);
				for (int x = 0; x < px; x++) {
					const unsigned char *p = rgba + ((size_t)y * (size_t)px + (size_t)x) * 4;
					uint32_t a = p[3];
					uint32_t r = p[0] * a / 255, g = p[1] * a / 255, b = p[2] * a / 255;
					row[x] = a << 24 | r << 16 | g << 8 | b;
				}
			}
			cairo_surface_mark_dirty(out);
		}
	}
	free(rgba);
	nsvgDeleteRasterizer(rast);
	return out;
}

static cairo_surface_t *draw_png(cairo_surface_t *src, int px) {
	int w = cairo_image_surface_get_width(src), h = cairo_image_surface_get_height(src);
	cairo_surface_t *out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
	cairo_t *cr = cairo_create(out);
	double big = w > h ? w : h;
	if (big > 0) {
		double sc = px / big;
		cairo_translate(cr, (px - w * sc) / 2.0, (px - h * sc) / 2.0);
		cairo_scale(cr, sc, sc);
		cairo_set_source_surface(cr, src, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
		cairo_paint(cr);
	}
	cairo_destroy(cr);
	return out;
}

static cairo_surface_t *src_draw(const struct icon_src *src, int px) {
	if (px <= 0) return NULL;
	return src->svg ? draw_svg(src->svg, px) : src->png ? draw_png(src->png, px)
														: NULL;
}

cairo_surface_t *ui_icon_render(const char *path, int px) {
	struct icon_src src;
	if (!path || !src_load(path, &src)) return NULL;
	cairo_surface_t *out = src_draw(&src, px);
	src_free(&src);
	return out;
}

bool ui_icon_render_sizes(const char *path, const int *px, size_t n, cairo_surface_t **out) {
	struct icon_src src;
	if (!path || !src_load(path, &src)) return false;
	for (size_t i = 0; i < n; i++)
		out[i] = src_draw(&src, px[i]);
	src_free(&src);
	return true;
}

bool ui_icon_supported(const char *path) {
	return icon_kind(path) != ICON_NONE;
}

bool ui_icon_is_file(const char *value) {
	return value && (value[0] == '/' || strncmp(value, "~/", 2) == 0);
}

char *ui_icon_file(const char *value) {
	return ui_icon_is_file(value) ? paths_expand_tilde(value) : NULL;
}
