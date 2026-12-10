// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/region.h"

#include "capture/region_plan.h"
#include "config/config.h"
#include "log.h"
#include "region/edit_persist.h"
#include "region/window_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"
#include "util/rect.h"
#include "wl/wl.h"
#include "wm/wm.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

void gregion_apply_config(struct ro_state *st, struct config *cfg, bool annotate_mode,
						  struct grabit_wl_state *s, const struct rect *snap_rects,
						  size_t n_snap_rects) {
	bool snap_enabled = true;
	st->ts.cfg = cfg;
	edit_swatches_default(st->swatches);
	if (cfg) {
		const char *v = config_get(cfg, "region.window_snap");
		if (v && strcmp(v, "false") == 0) snap_enabled = false;
		if (snap_enabled && n_snap_rects == 0)
			st->snap_radius = region_window_outer_radius(cfg, NULL);
		v = config_get(cfg, "region.snap_animation");
		st->snap_anim = v && strcmp(v, "true") == 0;
		if (st->snap_anim && !snap_enabled)
			log_warn("region.snap_animation needs region.window_snap; ignoring it");
		v = config_get(cfg, "region.confirm");
		if (v && strcmp(v, "true") == 0) st->confirm_mode = true;
		v = config_get(cfg, "edit.multi_select");
		st->multi_select_mods = v ? gkb_mod_from_name(v) : 0;
		if (!st->multi_select_mods) st->multi_select_mods = KB_MOD_CTRL;
		v = config_get(cfg, "region.show_coords");
		if (v && strcmp(v, "true") == 0) st->show_coords = true;
		v = config_get(cfg, "region.magnifier_edits");
		st->magnifier_edits = !(v && strcmp(v, "false") == 0);
		v = config_get(cfg, "edit.eyedropper_edits");
		st->eyedropper_edits = !(v && strcmp(v, "false") == 0);
		st->current_style =
			(enum stroke_style)edit_line_style_from_str(config_get(cfg, "edit.line_style"));
		v = config_get(cfg, "edit.smooth");
		st->current_smooth = v && strcmp(v, "true") == 0;
		v = config_get(cfg, "edit.instant_capture");
		if (v && strcmp(v, "true") == 0) st->edit_instant = true;
		v = config_get(cfg, "edit.start_with_tool");
		if (annotate_mode && v && strcmp(v, "true") == 0) st->region_locked = true;
		v = config_get(cfg, "edit.swatches");
		if (v) {
			uint32_t sw[EDIT_SWATCH_COUNT];
			if (edit_swatches_parse(v, sw))
				memcpy(st->swatches, sw, sizeof sw);
			else
				log_warn("edit.swatches: need %d colors separated by commas; "
						 "using the defaults",
						 EDIT_SWATCH_COUNT);
		}
		v = config_get(cfg, "edit.toolbar_placement");
		if (st->win) annotate_mode = false;
		if (annotate_mode && v && strcmp(v, "attach") == 0)
			st->tb_place = TB_PLACE_ATTACH;
		v = config_get(cfg, "edit.toolbar_output");
		if (annotate_mode && v) {
			st->tb_out = grabit_wl_output_by_name(s, v);
			st->tb_lock = st->tb_out;
			if (!st->tb_out)
				log_warn("edit.toolbar_output: output `%s` not found; using primary", v);
			else if (st->tb_place == TB_PLACE_ATTACH)
				log_warn("edit.toolbar_placement attach conflicts with "
						 "edit.toolbar_output; ignoring it");
		}
		v = config_get(cfg, "edit.toolbar_pos");
		if (annotate_mode && st->tb_place == TB_PLACE_TOP && v) {
			char oname[64];
			int32_t rx, ry;
			if (edit_toolbar_pos_parse(v, oname, sizeof oname, &rx, &ry)) {
				struct grabit_output *go = grabit_wl_output_by_name(s, oname);
				if (go) {
					st->tb_out = go;
					st->tb_x = go->x + rx;
					st->tb_y = go->y + ry;
					st->tb_moved = true;
				}
			}
		}
	}
	if (snap_rects && n_snap_rects > 0) {
		st->snap_windows = calloc(n_snap_rects, sizeof *st->snap_windows);
		if (st->snap_windows) {
			for (size_t i = 0; i < n_snap_rects; i++)
				st->snap_windows[i].r = snap_rects[i];
			st->n_snap_windows = n_snap_rects;
		}
	} else if (snap_enabled && !st->win) {
		struct wm_window *wins = NULL;
		size_t n = 0;
		if (grabit_wm_windows(cfg ? config_get(cfg, "region.snap_ignore") : NULL, &wins,
							  &n) != 0) {
			log_debug("region: window snap disabled (no compositor window geometry)");
			return;
		}
		for (size_t i = 0; i < n; i++)
			wins[i].r = region_window_with_border(st->wls, cfg, wins[i].r);
		st->snap_windows = wins;
		st->n_snap_windows = n;
	}
}

void gregion_create_surfaces(struct ro_state *st, struct grabit_wl_state *s) {
	for (size_t i = 0; i < st->n_outs; i++) {
		struct ro_output *o = &st->outs[i];
		o->st = st;
		o->go = s->outputs[i];
		o->idx = i;

		o->surface = wl_compositor_create_surface(s->compositor);
		o->layer_surface = grabit_wl_layer_fullscreen(
			s, o->surface, o->go->wl_output, "grabit-region",
			ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE,
			NULL, NULL);
		if (!o->layer_surface) {
			log_error("region: layer_surface creation failed for output %zu", i);
			st->cancelled = true;
			st->finished = true;
			break;
		}
		region_render_attach_layer(o);

		wl_surface_commit(o->surface);
	}
}

void gregion_seat_acquire(struct ro_state *st, struct grabit_wl_state *s) {
	if (s->seat_caps & WL_SEAT_CAPABILITY_POINTER)
		st->pointer = wl_seat_get_pointer(s->seat);
	if (s->seat_caps & WL_SEAT_CAPABILITY_TOUCH)
		st->touch = wl_seat_get_touch(s->seat);
	st->keyboard = wl_seat_get_keyboard(s->seat);
	region_input_attach(st);
}

static void gregion_seat_release(struct ro_state *st) {
	if (st->pointer) wl_pointer_release(st->pointer);
	if (st->touch) wl_touch_release(st->touch);
	if (st->keyboard) wl_keyboard_release(st->keyboard);
	st->pointer = NULL;
	st->touch = NULL;
	st->keyboard = NULL;
}

void gregion_select_teardown(struct ro_state *st, struct grabit_wl_state *s) {
	st->cleanup = true;
	gregion_seat_release(st);
	wl_display_roundtrip(s->display);

	for (size_t i = 0; i < st->n_outs; i++) {
		struct ro_output *o = &st->outs[i];
		grabit_wl_callback_drop(&o->frame_cb);
		if (o->surface) {
			wl_surface_attach(o->surface, NULL, 0, 0);
			wl_surface_commit(o->surface);
		}
	}
	wl_display_roundtrip(s->display);

	for (size_t i = 0; i < st->n_outs; i++) {
		struct ro_output *o = &st->outs[i];
		region_render_free_buffer(o);
		if (o->layer_surface) zwlr_layer_surface_v1_destroy(o->layer_surface);
		if (i == 0) region_window_destroy(st);
		if (o->surface) wl_surface_destroy(o->surface);
	}
	free(st->outs);
	grabit_wm_windows_free(st->snap_windows, st->n_snap_windows);

	region_color_picker_release_cache(st);

	if (st->cursor_shape) wp_cursor_shape_device_v1_destroy(st->cursor_shape);
	if (st->cursor_surface) wl_surface_destroy(st->cursor_surface);
	if (st->cursor_theme) wl_cursor_theme_destroy(st->cursor_theme);

	if (st->xkb_state) xkb_state_unref(st->xkb_state);
	if (st->xkb_keymap) xkb_keymap_unref(st->xkb_keymap);
	if (st->xkb_ctx) xkb_context_unref(st->xkb_ctx);

	free(st->pen_points);
	region_undo_free(st);
	textsel_free(&st->ts);
	if (st->undo_timer_fd >= 0) close(st->undo_timer_fd);
	if (st->tooltip_timer_fd >= 0) close(st->tooltip_timer_fd);
	if (st->nudge_timer_fd >= 0) close(st->nudge_timer_fd);
}
