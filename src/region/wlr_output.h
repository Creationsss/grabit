// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_WLR_OUTPUT_H
#define GRABIT_REGION_WLR_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo/cairo.h>

#include "util/rect.h"
#include "util/util.h"

struct grabit_output;
struct ro_state;
struct wl_callback;
struct wl_surface;
struct zwlr_layer_surface_v1;

struct ro_output {
	struct ro_state *st;
	struct grabit_output *go;
	size_t idx;

	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer_surface;

	int32_t width;
	int32_t height;
	int32_t pixel_width;
	int32_t pixel_height;
	int32_t scale;
	bool configured;

	struct grabit_shm_pool pool;

	struct rect area;
	double vx;
	double vy;
	double vs;

	cairo_surface_t *cairo_frozen;
	cairo_pattern_t *cairo_frozen_pat;

	cairo_surface_t *view_cache;
	cairo_surface_t *view_annos;
	double va_vx;
	double va_vy;
	double va_vs;
	double vc_vx;
	double vc_vy;
	double vc_vs;
	uint64_t vc_anno_ver;
	uint64_t anno_ver;

	cairo_surface_t *anno_cache;
	size_t anno_cache_gen;
	struct rect anno_cache_sel;
	int32_t anno_cache_skip;
	uint64_t anno_cache_spot;

	bool dirty;
	struct wl_callback *frame_cb;
};

#endif
