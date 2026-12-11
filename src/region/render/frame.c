// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_state.h"

#include "capture/capture.h"
#include "region/annotate/annotate.h"
#include "region/input/state.h"
#include "ui/cairo_util.h"
#include "ui/theme.h"
#include "util/util.h"
#include "wl/wl.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cairo/cairo.h>
#include <wayland-client.h>

#include "region/render/internal.h"
#include "region/window_internal.h"
#include "ui/colors.h"
#include "ui/widgets.h"

static void window_frozen_matrix(struct ro_output *o) {
	if (!o->cairo_frozen_pat || !o->st->frozen || o->area.w <= 0 || o->area.h <= 0) return;
	const struct image *img = &o->st->frozen[o->idx];
	double rx = (double)img->width / o->area.w;
	double ry = (double)img->height / o->area.h;
	cairo_matrix_t m;
	cairo_matrix_init(&m, rx / o->vs, 0, 0, ry / o->vs, (o->vx - o->area.x) * rx,
					  (o->vy - o->area.y) * ry);
	cairo_pattern_set_matrix(o->cairo_frozen_pat, &m);
	cairo_pattern_set_filter(o->cairo_frozen_pat,
							 o->vs >= rx ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
}

static void window_view_cache(struct ro_output *o, int32_t pw, int32_t ph, struct rect box) {
	bool had = gren_fit_surface(&o->view_cache, pw, ph);
	if (o->view_cache &&
		!(had && o->vc_vx == o->vx && o->vc_vy == o->vy && o->vc_vs == o->vs)) {
		cairo_t *vc = cairo_create(o->view_cache);
		cairo_set_operator(vc, CAIRO_OPERATOR_CLEAR);
		cairo_paint(vc);
		cairo_set_operator(vc, CAIRO_OPERATOR_OVER);
		cairo_rectangle(vc, box.x, box.y, box.w, box.h);
		if (o->cairo_frozen_pat)
			cairo_set_source(vc, o->cairo_frozen_pat);
		else
			cairo_set_source_rgba(vc, GUI_C_SHADE, 1);
		cairo_fill(vc);
		cairo_destroy(vc);
		cairo_surface_flush(o->view_cache);
		o->vc_vx = o->vx;
		o->vc_vy = o->vy;
		o->vc_vs = o->vs;
	}

	if (!region_editing(o->st)) return;
	had = gren_fit_surface(&o->view_annos, pw, ph);
	if (!o->view_annos || (had && o->va_vx == o->vx && o->va_vy == o->vy &&
						   o->va_vs == o->vs && o->vc_anno_ver == o->anno_ver))
		return;
	cairo_t *va = cairo_create(o->view_annos);
	cairo_set_operator(va, CAIRO_OPERATOR_CLEAR);
	cairo_paint(va);
	cairo_set_operator(va, CAIRO_OPERATOR_OVER);
	if (o->anno_cache) {
		cairo_translate(va, -o->vx * o->vs, -o->vy * o->vs);
		cairo_scale(va, o->vs, o->vs);
		gren_anno_cache_paint(va, o);
	}
	cairo_destroy(va);
	cairo_surface_flush(o->view_annos);
	o->va_vx = o->vx;
	o->va_vy = o->vy;
	o->va_vs = o->vs;
	o->vc_anno_ver = o->anno_ver;
}

void gren_output_redraw(struct ro_output *o) {
	if (!o->configured) return;
	o->dirty = false;

	const int32_t S = o->scale;
	const int32_t pw = o->pixel_width;
	const int32_t ph = o->pixel_height;
	const bool win = o->st->win != NULL;

	if (win) {
		region_window_view(o);
		window_frozen_matrix(o);
	} else {
		gren_overlay_view(o);
	}

	struct grabit_shm_slot *slot = grabit_shm_pool_next(
		o->st->wls->shm, "grabit-region", &o->pool, pw, ph);
	if (!slot) {
		o->dirty = true;
		return;
	}
	cairo_surface_t *dst = grabit_cairo_image_argb(slot->buf.map, pw, ph, pw * 4);
	if (!dst) return;
	cairo_t *cr = cairo_create(dst);

	struct rect box = win ? gren_view_rect(o, o->area) : (struct rect){0, 0, pw, ph};
	struct rect draw = {0}, sel = {0};
	bool draw_any = false, draw_is_snap = false;
	if (o->st->has_selection) {
		draw = region_sel_rect(o->st);
		draw_any = true;
	} else if (!o->st->region_locked && !o->st->dragging && o->st->snap_cur_alpha > 0.004) {
		draw = o->st->snap_cur;
		draw_any = draw_is_snap = true;
	}
	if (draw_any) sel = rect_intersect(gren_view_rect(o, draw), box);
	bool sel_visible = sel.w > 0;

	if (win) {
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		cairo_set_source_rgba(cr, 0, 0, 0, 0);
		cairo_paint(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
		region_window_draw_frame(cr, o);
		cairo_save(cr);
		grabit_cairo_rect_r(cr, 0, 0, pw, ph, ui_window_panel_radius(&o->st->win->frame) * S);
		cairo_clip(cr);
		cairo_rectangle(cr, 0, UI_TITLE_H * S, pw, ph - UI_TITLE_H * S);
		cairo_clip(cr);
		if (region_editing(o->st)) {
			struct annotation sp = {0};
			bool spot = gren_build_preview(o->st, &sp) &&
						(tool_is_layer(o->st->current_tool) ||
						 tool_samples_backdrop(o->st->current_tool));
			gren_anno_cache_ensure(o, o->cairo_frozen, spot ? &sp : NULL);
		}
		window_view_cache(o, pw, ph, box);
		if (o->view_cache) {
			cairo_set_source_surface(cr, o->view_cache, 0, 0);
			cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
			cairo_paint(cr);
		}
	} else {
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		if (o->cairo_frozen_pat)
			cairo_set_source(cr, o->cairo_frozen_pat);
		else
			cairo_set_source_rgba(cr, GUI_C_SHADE, 0);
		cairo_paint(cr);
	}

	struct dim_args dim = {box, sel, S, sel_visible, draw_is_snap};
	if (!win || !region_editing(o->st)) gren_paint_dim(cr, o, &dim);

	struct annotation preview = {0};
	const struct annotation *live = NULL;
	if (region_editing(o->st)) {
		cairo_save(cr);
		cairo_translate(cr, -o->vx * o->vs, -o->vy * o->vs);
		cairo_scale(cr, o->vs, o->vs);
		gren_build_preview(o->st, &preview);
		bool spot_preview = o->st->drawing &&
							(tool_is_layer(o->st->current_tool) ||
							 (win && tool_samples_backdrop(o->st->current_tool)));
		if (o->st->drawing && !spot_preview) live = &preview;
		if (win) {
			const struct annotation_list *al = o->st->out_annos;
			cairo_save(cr);
			cairo_rectangle(cr, o->area.x, o->area.y, o->area.w, o->area.h);
			cairo_clip(cr);
			cairo_push_group(cr);
			if (o->view_annos) {
				cairo_save(cr);
				cairo_identity_matrix(cr);
				cairo_set_source_surface(cr, o->view_annos, 0, 0);
				cairo_paint(cr);
				cairo_restore(cr);
			}
			if (region_anno_dragging(o->st))
				for (size_t i = 0; i < al->n; i++)
					if (al->items[i].selected) annotation_paint(cr, &al->items[i], 1.0);
			if (live) annotation_paint(cr, live, 1.0);
			cairo_pop_group_to_source(cr);
			cairo_paint(cr);
			cairo_restore(cr);
			cairo_save(cr);
			cairo_identity_matrix(cr);
			gren_paint_dim(cr, o, &dim);
			cairo_restore(cr);
		} else {
			gren_anno_cache_ensure(o, dst, spot_preview ? &preview : NULL);
			gren_paint_annos(cr, o, live);
		}
		if (o->st->anno_edit_mode) gren_paint_anno_selection(cr, o->st);
		if (o->st->text_input_active) gren_paint_typing(cr, o->st);
		textsel_render_marks(cr, o);
		cairo_restore(cr);
	}

	if (sel_visible) {
		cairo_set_source_rgba(cr, GUI_C_INK, draw_is_snap ? 0.45 : 0.9);
		cairo_set_line_width(cr, (double)S);
		double dashes[2] = {4.0 * S, 4.0 * S};
		cairo_set_dash(cr, dashes, 2, 0);
		double half = (double)S * 0.5;
		cairo_rectangle(cr, (double)sel.x + half, (double)sel.y + half, (double)sel.w - (double)S,
						(double)sel.h - (double)S);
		cairo_stroke(cr);
		cairo_set_dash(cr, NULL, 0, 0);

		if (!draw_is_snap) {
			char dims[32];
			snprintf(dims, sizeof dims, "%dx%d", draw.w, draw.h);
			ui_set_font(cr, 14.0 * S, CAIRO_FONT_WEIGHT_BOLD);
			cairo_text_extents_t ext;
			cairo_text_extents(cr, dims, &ext);
			double tx = (double)(sel.x + sel.w) - ext.width - 14.0 * S;
			double ty = (double)(sel.y + sel.h) - 14.0 * S;
			cairo_set_source_rgba(cr, GUI_C_SHADE, 0.7);
			grabit_cairo_rect_r(cr, tx - 4.0 * S, ty - ext.height - 2.0 * S,
								ext.width + 8.0 * S, ext.height + 6.0 * S,
								grabit_ui_radius(GUI_R_TIP) * S);
			cairo_fill(cr);
			cairo_set_source_rgba(cr, GUI_C_INK, 1);
			cairo_move_to(cr, tx, ty);
			cairo_show_text(cr, dims);
		}
	}

	char confirm_key[64], cancel_key[64];
	region_keybind_first(&o->st->keys, KA_CONFIRM, confirm_key, sizeof confirm_key);
	region_keybind_first(&o->st->keys, KA_CANCEL, cancel_key, sizeof cancel_key);
	char capture_hint[160];
	snprintf(capture_hint, sizeof capture_hint, "%s to capture, %s to cancel",
			 confirm_key[0] ? confirm_key : "enter", cancel_key[0] ? cancel_key : "esc");

	if (o->st->region_locked) {
		if (region_editing(o->st) && o->st->text_input_active &&
			(win || rect_contains((struct rect){o->go->x, o->go->y,
												o->go->logical_width, o->go->logical_height},
								  o->st->text_x, o->st->text_y))) {
			gren_render_bottom_hint(cr, o,
									o->st->text_len > 0
										? "type more, ctrl+v pastes, enter to commit, esc to cancel"
										: "type your text, ctrl+v pastes, enter to commit, esc to cancel");
		}

		if (o->st->has_selection) gren_paint_handles(cr, o, S);
		if (!region_editing(o->st) && sel_visible) gren_render_bottom_hint(cr, o, capture_hint);
	}

	if (win) cairo_restore(cr);

	if (region_editing(o->st) && gren_hint_output(o->st) == o->go) {
		const char *hint = NULL;
		char discard_hint[160];
		if (o->st->discard_armed) {
			snprintf(discard_hint, sizeof discard_hint,
					 "%s again or the close button discards your edits",
					 cancel_key[0] ? cancel_key : "esc");
			hint = discard_hint;
		} else if (o->st->eyedropper_mode)
			hint = "click anywhere to sample a color, esc to cancel";
		else if (!region_toolbar_visible(o->st)) {
			if (o->st->has_selection)
				hint = capture_hint;
			else if (o->st->n_snap_windows > 0)
				hint = "drag or click a window, esc to cancel";
			else
				hint = "drag to select a region, esc to cancel";
		}
		if (hint) gren_render_bottom_hint(cr, o, hint);
	}

	if (region_editing(o->st)) {
		textsel_render_chrome(cr, o);
		region_toolbar_render(cr, o);
		region_color_picker_render(cr, o);
		region_tool_picker_render(cr, o);
		region_toolbar_tooltip_render(cr, o);
	}

	if (region_magnifier_active(o)) region_magnifier_render(cr, o, live);
	if (region_coords_active(o)) region_coords_render(cr, o);

	cairo_destroy(cr);
	cairo_surface_flush(dst);
	cairo_surface_destroy(dst);

	grabit_wl_callback_drop(&o->frame_cb);
	o->frame_cb = wl_surface_frame(o->surface);
	wl_callback_add_listener(o->frame_cb, &gren_frame_listener_g, o);

	grabit_shm_slot_attach(o->surface, slot);
	wl_surface_damage_buffer(o->surface, 0, 0, pw, ph);
	wl_surface_commit(o->surface);
}
