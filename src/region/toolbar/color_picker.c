// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/toolbar/color_picker_internal.h"
#include "region/toolbar/internal.h"
#include "region/wlr_state.h"
#include "util/util.h"

#include <stdbool.h>
#include <stdint.h>

static int32_t color_picker_total_h(void) {
	return COLOR_PICKER_GRID_H + COLOR_PICKER_INPUT_GAP + COLOR_PICKER_INPUT_H;
}

struct rect region_color_picker_rect(const struct ro_state *st) {
	struct rect r = {0, 0, COLOR_PICKER_W, COLOR_PICKER_GRID_H};
	if (!region_toolbar_popup_pos(st, TB_COLOR_CURRENT, COLOR_PICKER_W, color_picker_total_h(),
								  COLOR_PICKER_GAP, &r.x, &r.y))
		return (struct rect){0};
	return r;
}

struct rect region_color_input_rect(const struct ro_state *st) {
	struct rect g = region_color_picker_rect(st);
	if (g.w <= 0) return (struct rect){0};
	int32_t btns = st->swatch_edit >= 0 ? 2 : 1;
	return (struct rect){g.x, g.y + g.h + COLOR_PICKER_INPUT_GAP,
						 g.w - btns * (COLOR_PICKER_INPUT_H + COLOR_PICKER_INPUT_BTN_GAP), COLOR_PICKER_INPUT_H};
}

struct rect region_color_eyedropper_rect(const struct ro_state *st) {
	struct rect g = region_color_picker_rect(st);
	if (g.w <= 0) return (struct rect){0};
	return (struct rect){g.x + g.w - COLOR_PICKER_INPUT_H, g.y + g.h + COLOR_PICKER_INPUT_GAP, COLOR_PICKER_INPUT_H,
						 COLOR_PICKER_INPUT_H};
}

struct rect region_color_reset_rect(const struct ro_state *st) {
	if (st->swatch_edit < 0) return (struct rect){0};
	struct rect r = region_color_eyedropper_rect(st);
	if (r.w > 0) r.x -= COLOR_PICKER_INPUT_H + COLOR_PICKER_INPUT_BTN_GAP;
	return r;
}

void gcp_hsl_to_rgb(double h, double s, double l, double *r, double *g, double *b) {
	if (s <= 0.0) {
		*r = *g = *b = l;
		return;
	}
	double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
	double p = 2.0 * l - q;
	double hk = h / 360.0;
	double t[3] = {hk + 1.0 / 3.0, hk, hk - 1.0 / 3.0};
	double *out[3] = {r, g, b};
	for (int i = 0; i < 3; i++) {
		double tc = t[i];
		if (tc < 0) tc += 1.0;
		if (tc > 1) tc -= 1.0;
		double v;
		if (tc < 1.0 / 6.0)
			v = p + (q - p) * 6.0 * tc;
		else if (tc < 0.5)
			v = q;
		else if (tc < 2.0 / 3.0)
			v = p + (q - p) * (2.0 / 3.0 - tc) * 6.0;
		else
			v = p;
		*out[i] = v;
	}
}

bool region_color_picker_pick(const struct ro_state *st, int32_t abs_x, int32_t abs_y,
							  uint32_t *out_color) {
	struct rect p = region_color_picker_rect(st);
	if (p.w <= 0 || p.h <= 0) return false;
	int32_t lx = i32max(0, i32min(abs_x - p.x, p.w - 1));
	int32_t ly = i32max(0, i32min(abs_y - p.y, p.h - 1));
	double h = (double)lx / (double)p.w * 360.0;
	double l = 1.0 - (double)ly / (double)(p.h - 1);
	double rd, gd, bd;
	gcp_hsl_to_rgb(h, 1.0, l, &rd, &gd, &bd);
	*out_color = (uint32_t)(rd * 255.0 + 0.5) << 16 | (uint32_t)(gd * 255.0 + 0.5) << 8 | (uint32_t)(bd * 255.0 + 0.5);
	return true;
}
