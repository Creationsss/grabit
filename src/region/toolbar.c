// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/edit_persist.h"
#include "region/toolbar_internal.h"

#include "region/wlr_input_state.h"
#include "ui/cairo_util.h"
#include "ui/colors.h"
#include "ui/theme.h"
#include "wl/wl.h"

#include <math.h>

#include <cairo/cairo.h>

_Static_assert(TB_SWATCH_COUNT == EDIT_SWATCH_COUNT,
			   "toolbar swatch row must match edit.swatches");

static bool button_active(const struct ro_state *st, enum tb_action act) {
	if (act == TB_REGION) return !st->region_locked;
	if (act == TB_EDIT) return st->anno_edit_mode && !st->ts.on;
	if (act == TB_TEXT_SELECT) return st->ts.on;
	bool tool_active = st->region_locked && !st->anno_edit_mode && !st->ts.on;
	const struct tool_group *g = toolbar_tool_group(act);
	if (g)
		return st->picker_group == act ||
			   (tool_active && toolbar_group_of_tool(st->current_tool) == g);
	int32_t stool = toolbar_standalone_tool(act);
	if (stool >= 0)
		return tool_active && st->current_tool == (enum tool_kind)stool;
	if (act >= TB_SWATCH_0 && act <= TB_SWATCH_5)
		return region_active_color(st) == st->swatches[act - TB_SWATCH_0];
	return act == TB_UNDO && st->undo_held;
}

static void paint_button_bg(cairo_t *cr, const struct ro_state *st,
							enum tb_action act, bool active, int32_t S,
							double bxi, double byi, double bwi, double bhi) {
	double pad = 3.0 * S;
	static const double RAISED[] = {GUI_C_RAISED}, ACTIVE[] = {GUI_C_ACCENT_ACTIVE},
						SAVE[] = {GUI_C_SUCCESS}, CANCEL[] = {GUI_C_DESTRUCTIVE_MUTED};
	const double *c = RAISED;
	double aa = 0.94;
	if (active) {
		c = ACTIVE;
		aa = 0.92;
	} else if (act == TB_SAVE) {
		c = SAVE;
		aa = st->has_selection ? 0.96 : 0.35;
	} else if (act == TB_CANCEL) {
		c = CANCEL;
		aa = 0.96;
	}
	grabit_ui_button_source(cr, c, aa, (int)act == st->hovered_button,
							(int)act == st->pressed_button);
	grabit_cairo_rect_r(cr, bxi + pad, byi + pad, bwi - pad * 2, bhi - pad * 2,
						grabit_ui_radius(GUI_R_BTN) * S);
	cairo_fill(cr);
}

static void paint_slider(cairo_t *cr, struct ro_state *st, int32_t S,
						 double bxi, double bwi, double cyi) {
	double pad_in = 10.0 * S;
	double tk_x0 = bxi + pad_in;
	double tk_x1 = bxi + bwi - pad_in;
	cairo_set_source_rgba(cr, GUI_C_TRACK, 1);
	cairo_set_line_width(cr, 2.0 * S);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to(cr, tk_x0, cyi);
	cairo_line_to(cr, tk_x1, cyi);
	cairo_stroke(cr);

	int32_t lo, hi;
	int32_t val = region_active_slider(st, &lo, &hi);
	val = i32max(lo, i32min(val, hi));
	double frac = (double)(val - lo) / (double)(hi - lo);
	double kx = tk_x0 + frac * (tk_x1 - tk_x0);
	double kr = (3.0 + frac * 6.0) * S;
	cairo_set_source_rgba(cr, GUI_C_ACCENT, 1);
	cairo_arc(cr, kx, cyi, kr, 0, 2.0 * M_PI);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.55);
	cairo_set_line_width(cr, 1.0 * S);
	cairo_arc(cr, kx, cyi, kr, 0, 2.0 * M_PI);
	cairo_stroke(cr);
}

static void paint_tool_icon(cairo_t *cr, const struct ro_state *st, enum tb_action act,
							double cxi, double cyi, double s_icon) {
	static toolbar_icon_fn *const ICONS[TB_BTN_COUNT] = {
		[TB_REGION] = toolbar_icon_region,
		[TB_EDIT] = toolbar_icon_select,
		[TB_TEXT_SELECT] = toolbar_icon_text_select,
		[TB_REDO] = toolbar_icon_redo,
		[TB_UNDO] = toolbar_icon_undo,
		[TB_SAVE] = toolbar_icon_save,
		[TB_CANCEL] = toolbar_icon_cancel,
	};
	const struct tool_group *g = toolbar_tool_group(act);
	int32_t stool = toolbar_standalone_tool(act);
	if (g)
		toolbar_icon_for_tool(cr, st->group_tool[toolbar_group_index(g)], cxi, cyi, s_icon);
	else if (stool >= 0)
		toolbar_icon_for_tool(cr, (enum tool_kind)stool, cxi, cyi, s_icon);
	else if (act == TB_POPOUT)
		(st->win ? toolbar_icon_fit : toolbar_icon_popout)(cr, cxi, cyi, s_icon);
	else if (ICONS[act])
		ICONS[act](cr, cxi, cyi, s_icon);
}

void region_toolbar_render(cairo_t *cr, const struct ro_output *o) {
	int32_t S = o->scale;
	struct rect t;
	region_toolbar_rect(o->st, &t);
	if (!grabit_output_overlaps(o->go, t)) return;

	double bx0 = (double)(t.x - o->go->x) * S;
	double by0 = (double)(t.y - o->go->y) * S;
	double bw = (double)t.w * S;
	double bh = (double)t.h * S;

	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

	grabit_ui_panel(cr, bx0, by0, bw, bh, (double)S);

	for (int i = 0; i < TB_BTN_COUNT; i++) {
		enum tb_action act = (enum tb_action)i;
		struct rect l = toolbar_btn_rect_local(act, t.w);
		double bxi = bx0 + (double)l.x * S;
		double byi = by0 + (double)l.y * S;
		double bwi = (double)l.w * S;
		double bhi = (double)l.h * S;

		if (region_toolbar_style_slot(o->st, act)) continue;
		bool active = button_active(o->st, act);
		double cxi = bxi + bwi / 2.0, cyi = byi + bhi / 2.0;
		double s_icon = (double)l.h * S * 0.6;
		if (act >= TB_SWATCH_0 && act <= TB_SWATCH_5) {
			toolbar_color_swatch(cr, cxi, cyi, s_icon, o->st->swatches[act - TB_SWATCH_0], active);
			continue;
		}
		if (act == TB_COLOR_CURRENT) {
			toolbar_color_current(cr, cxi, cyi, s_icon, region_active_color(o->st), o->st->color_picker_open);
			continue;
		}
		if (act == TB_WIDTH_SLIDER) {
			paint_slider(cr, o->st, S, bxi, bwi, cyi);
			continue;
		}
		paint_button_bg(cr, o->st, act, active, S, bxi, byi, bwi, bhi);
		double ia = (act == TB_SAVE && !o->st->has_selection) ? 0.45 : 1.0;
		if (active)
			cairo_set_source_rgba(cr, GUI_C_INK, ia);
		else
			cairo_set_source_rgba(cr, GUI_C_TEXT, ia);
		paint_tool_icon(cr, o->st, act, cxi, cyi, s_icon);
	}
	textsel_render_toolbar(cr, o);

	cairo_restore(cr);
}
