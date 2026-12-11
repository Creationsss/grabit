// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/internal.h"

#include "region/edit_persist.h"
#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/settings/view.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/window.h"

#include <string.h>

void set_draw_icon(struct settings_state *st, cairo_t *cr, const char *name, double x,
				   double cy) {
	double scale = set_ui_scale(st);
	int px = (int)(SET_ICON_PX * scale + 0.5);
	cairo_surface_t *s = set_icon(st, name, px);
	if (!s) return;
	size_t n = strlen(name);
	bool symbolic = n > 9 && strcmp(name + n - 9, "-symbolic") == 0;
	cairo_save(cr);
	cairo_translate(cr, x, cy - SET_ICON_PX / 2.0);
	cairo_scale(cr, 1.0 / scale, 1.0 / scale);
	if (symbolic) {
		cairo_set_source_rgba(cr, GUI_C_TEXT, 0.9);
		cairo_mask_surface(cr, s, 0, 0);
	} else {
		cairo_set_source_surface(cr, s, 0, 0);
		cairo_paint(cr);
	}
	cairo_restore(cr);
}

static bool pressed(const struct settings_state *st, size_t i, enum set_part part) {
	return st->press_row == i && st->press_part == part;
}

static bool hovered(const struct settings_state *st, size_t i, enum set_part part) {
	return st->hover_row == i && st->hover_part == part;
}

static void draw_select(struct settings_state *st, cairo_t *cr, size_t i,
						const struct set_row *r, const struct set_rect *c, bool focused) {
	bool open = st->popup == POPUP_SELECT && st->popup_row == i;
	ui_field_bg(cr, c->x, c->y, c->w, c->h, focused || open);
	set_draw_selection(cr, c->x, c->y, c->w, c->h, false, hovered(st, i, SP_CONTROL) && !open, 0.04);
	set_icons_ensure(st, (struct set_row *)r, false);
	size_t idx = set_dd_index_of(st, r);
	const char *label = set_dd_label(r, idx);
	double tx = c->x + 8;
	if (set_row_has_icons(r)) {
		set_draw_icon(st, cr, set_dd_value(r, idx), c->x + 8, c->y + c->h / 2.0);
		tx += SET_ICON_PX + 8;
	}
	ui_draw_text_fit(cr, tx, c->y + (c->h - 16) / 2.0, c->x + c->w - 26 - tx, label, 13,
					 CAIRO_FONT_WEIGHT_NORMAL, 0.92);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.7);
	ui_chevron_draw(cr, c->x + c->w - 15, c->y + c->h / 2.0, 8, open);
}

static const char *placeholder(const struct set_row *r) {
	const char *ex = r->info.example;
	if (r->info.kind != CFG_KIND_TEXT || !ex || strlen(ex) > 40) return NULL;
	if (strstr(ex, "; ") || strstr(ex, " | ") || strchr(ex, '`')) return NULL;
	return ex;
}

static void ring(cairo_t *cr, const struct set_rect *c, double alpha, double width) {
	grabit_ui_accent(cr, alpha);
	ui_stroke_rect(cr, c->x, c->y, c->w, c->h, grabit_ui_radius(GUI_R_BTN), width);
}

void set_focus_ring(cairo_t *cr, const struct set_rect *c) {
	ring(cr, c, 0.6, 1.0);
}

static void draw_field(struct settings_state *st, cairo_t *cr, const struct set_row *r,
					   const struct set_rect *c, bool focused) {
	bool capture = st->capture.row == r;
	bool editing = st->editing && focused && !capture;
	char keys[256] = "";
	if (capture) region_keybind_list_join(&st->capture.binds, keys, sizeof keys);
	ui_text_draw(cr, editing ? &st->edit : NULL, c->x, c->y, c->w, c->h, 0,
				 !capture && set_masked(r), capture ? keys : set_effective(st, r),
				 capture ? "press keys" : placeholder(r));
	if (capture)
		ring(cr, c, 0.9, 1.5);
	else if (!editing && focused && st->focus_visible)
		set_focus_ring(cr, c);
}

static void draw_aux(struct settings_state *st, cairo_t *cr, size_t i,
					 const struct set_row *r) {
	struct set_rect a;
	if (!set_part_rect(st, r, SP_AUX, &a)) return;
	double mx = a.x + a.w / 2.0, my = a.y + a.h / 2.0;
	if (r->aux == AUX_SWATCH) {
		uint32_t rgb = 0;
		ui_field_bg(cr, a.x, a.y, a.w, a.h, false);
		if (edit_color_try(set_effective(st, r), &rgb)) {
			grabit_cairo_set_source_argb(cr, rgb, 1.0);
			grabit_cairo_rect_r(cr, a.x + 5, a.y + 5, a.w - 10, a.h - 10,
								grabit_ui_radius(GUI_R_GLYPH));
			cairo_fill(cr);
		}
		return;
	}
	ui_button_draw(cr, a.x, a.y, a.w, a.h, NULL, hovered(st, i, SP_AUX),
				   pressed(st, i, SP_AUX));
	if (r->aux == AUX_EYE)
		ui_eye_icon_draw(cr, mx, my, 20, !r->reveal, 0.8);
	else
		ui_record_icon_draw(cr, mx, my, 20, 0.8);
}

static void draw_stepper(struct settings_state *st, cairo_t *cr, size_t i,
						 const struct set_row *r, enum set_part part, const char *label) {
	struct set_rect b;
	set_part_rect(st, r, part, &b);
	bool on = set_step_enabled(st, r, part == SP_MINUS ? -1 : 1);
	if (!on) cairo_push_group(cr);
	ui_button_draw(cr, b.x, b.y, b.w, b.h, label, on && hovered(st, i, part),
				   on && pressed(st, i, part));
	if (on) return;
	cairo_pop_group_to_source(cr);
	cairo_paint_with_alpha(cr, 0.35);
}

void set_draw_reset(struct settings_state *st, cairo_t *cr, size_t i, const struct set_row *r,
					bool active) {
	struct set_rect b;
	if (!set_part_rect(st, r, SP_RESET, &b)) return;
	if (st->hover_row != i && !(active && st->focus_visible)) return;
	bool hot = hovered(st, i, SP_RESET);
	set_draw_selection(cr, b.x, b.y, b.w, b.h, false, hot, pressed(st, i, SP_RESET) ? 0.16 : 0.09);
	ui_reset_icon_draw(cr, b.x + b.w / 2.0, b.y + b.h / 2.0, b.w, hot ? 0.95 : 0.6);
}

void set_draw_controls(struct settings_state *st, cairo_t *cr, size_t i, struct set_row *r,
					   bool active, bool focused) {
	struct set_rect c;
	set_part_rect(st, r, SP_CONTROL, &c);
	for (size_t k = 0; k < SET_ALT_BTNS; k++) {
		enum set_part part = (enum set_part)(SP_ALT + k);
		struct set_rect alt;
		if (set_part_rect(st, r, part, &alt))
			ui_button_draw(cr, alt.x, alt.y, alt.w, alt.h, r->alt[k].label, hovered(st, i, part),
						   pressed(st, i, part));
	}
	if (r->button) {
		ui_button_draw(cr, c.x, c.y, c.w, c.h, r->button, hovered(st, i, SP_CONTROL),
					   pressed(st, i, SP_CONTROL));
		if (focused) set_focus_ring(cr, &c);
		return;
	}
	switch (r->info.kind) {
	case CFG_KIND_BOOL:
		ui_toggle_draw(cr, c.x, c.y, strcmp(set_effective(st, r), "true") == 0,
					   hovered(st, i, SP_CONTROL), focused);
		break;
	case CFG_KIND_ENUM:
		draw_select(st, cr, i, r, &c, focused);
		break;
	case CFG_KIND_INT:
		draw_stepper(st, cr, i, r, SP_MINUS, "\xe2\x88\x92");
		draw_stepper(st, cr, i, r, SP_PLUS, "+");
		draw_field(st, cr, r, &c, active);
		break;
	case CFG_KIND_TEXT:
	case CFG_KIND_KEYBIND:
		draw_field(st, cr, r, &c, active);
		break;
	}
	draw_aux(st, cr, i, r);
	if (r->error[0]) {
		cairo_set_source_rgba(cr, GUI_C_ERROR, 0.9);
		ui_stroke_rect(cr, c.x, c.y, c.w, c.h, grabit_ui_radius(GUI_R_BTN), 1.5);
	}
}
