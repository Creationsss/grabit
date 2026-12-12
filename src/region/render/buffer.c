// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "capture/capture.h"
#include "ui/cairo_util.h"
#include "util/log.h"
#include "util/util.h"
#include "wl/wl.h"

#include <cairo/cairo.h>
#include <wayland-client.h>

#include "region/render/internal.h"
#include "region/window_internal.h"

void gren_overlay_view(struct ro_output *o) {
	o->area = (struct rect){o->go->x, o->go->y, o->width, o->height};
	o->vx = o->go->x;
	o->vy = o->go->y;
	o->vs = o->scale;
}

static void release_frozen(struct ro_output *o) {
	cairo_pattern_destroy(o->cairo_frozen_pat);
	cairo_surface_destroy(o->cairo_frozen);
	o->cairo_frozen_pat = NULL;
	o->cairo_frozen = NULL;
}

void gren_output_configure(struct ro_output *o) {
	o->scale = grabit_output_scale(o->go);
	o->pixel_width = o->width * o->scale;
	o->pixel_height = o->height * o->scale;
	if (o->st->win)
		region_window_view(o);
	else
		gren_overlay_view(o);

	release_frozen(o);

	const struct image *frozen = o->st->frozen ? &o->st->frozen[o->idx] : NULL;
	if (frozen && frozen->bytes && frozen->width > 0 && frozen->height > 0) {
		cairo_format_t fmt = grabit_cairo_format_for_shm(frozen->format);
		o->cairo_frozen = grabit_cairo_image(frozen->bytes, fmt, frozen->width, frozen->height, frozen->stride);
		if (o->cairo_frozen) {
			o->cairo_frozen_pat = cairo_pattern_create_for_surface(o->cairo_frozen);
			cairo_matrix_t m;
			cairo_matrix_init_scale(&m, 1.0 / ((double)o->pixel_width / (double)frozen->width),
									1.0 / ((double)o->pixel_height / (double)frozen->height));
			cairo_pattern_set_matrix(o->cairo_frozen_pat, &m);
			cairo_pattern_set_filter(o->cairo_frozen_pat, CAIRO_FILTER_GOOD);
		}
	}

	wl_surface_set_buffer_scale(o->surface, o->scale);
}

void region_render_free_buffer(struct ro_output *o) {
	grabit_wl_callback_drop(&o->frame_cb);
	cairo_surface_destroy(o->view_cache);
	cairo_surface_destroy(o->view_annos);
	cairo_surface_destroy(o->anno_cache);
	o->view_cache = o->view_annos = o->anno_cache = NULL;
	release_frozen(o);
	grabit_shm_pool_finish(&o->pool);
}
