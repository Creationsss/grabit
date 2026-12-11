// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_INPUT_INTERNAL_H
#define GRABIT_REGION_INPUT_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "ui/window.h"

#include "region/region.h"
#include "region/wlr_state.h"

bool ginp_sample_color(const struct ro_output *o, bool edits, uint32_t *out);
bool ginp_frozen_px(const struct ro_state *st, const struct ro_output *o, int32_t *fx,
					int32_t *fy);
bool ginp_region_abort_active(struct ro_state *st);
bool ginp_toolbar_button_event(struct ro_state *st, uint32_t state);
bool ginp_toolbar_reachable(const struct ro_state *st);
extern const struct wl_pointer_listener ginp_pointer_listener_g;
extern const struct wl_touch_listener ginp_touch_listener_g;
int ginp_anno_corner_at(const struct ro_state *st, int32_t x, int32_t y);
int ginp_anno_hit_index(const struct ro_state *st, int32_t x, int32_t y);
int ginp_pick_cursor(const struct ro_state *st);
uint32_t ginp_region_nudge_for_key(struct ro_state *st, xkb_keysym_t sym, uint8_t mods);
void ginp_apply_cursor(struct ro_state *st, uint32_t serial, int kind);
void ginp_lock_or_finish(struct ro_state *st);
void ginp_mode_enter_anno_edit(struct ro_state *st);
void ginp_mode_enter_region(struct ro_state *st);
void ginp_mode_select_tool(struct ro_state *st, enum tool_kind t);
void ginp_mode_enter_text_select(struct ro_state *st);
bool ginp_select_bounds_if_empty(struct ro_state *st);
void ginp_button_event(struct ro_state *st, uint32_t time, uint32_t button, uint32_t state);
void ginp_refresh_cursor(struct ro_state *st);
void ginp_region_do_confirm(struct ro_state *st);
void ginp_request_cancel(struct ro_state *st);
void ginp_popout(struct ro_state *st);
void ginp_slider_set_width_from_cursor(struct ro_state *st, bool record);
void ginp_handle_text_input(struct ro_state *st, xkb_keysym_t sym, uint32_t key);

#endif
