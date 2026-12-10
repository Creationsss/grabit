// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_HIST_H
#define GRABIT_UI_SETTINGS_HIST_H

#include "ui/settings_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo/cairo.h>
#include <xkbcommon/xkbcommon.h>

#include "history/history.h"

int set_add_history_rows(struct settings_state *st, struct set_page *p);
int set_add_history_clear_rows(struct settings_state *st, struct set_page *p);
void set_refresh_history(struct settings_state *st);
bool set_history_poll(struct settings_state *st);
void set_history_check(struct settings_state *st);
const char *set_hist_row_text(struct settings_state *st, const struct set_row *r);
void set_hist_release(struct settings_state *st);
double set_hist_grid_h(struct settings_state *st);
void set_hist_grid_draw(struct settings_state *st, cairo_t *cr, const struct set_row *r,
						bool focused);
void set_hist_overlay_draw(struct settings_state *st, cairo_t *cr);
bool set_hist_poll_thumbs(struct settings_state *st);
bool set_hist_busy(const struct settings_state *st);
bool set_hist_playing(const struct settings_state *st);
void set_hist_grid_sync(struct settings_state *st);
void set_hist_grid_free(struct settings_state *st);
void set_hist_grid_key(struct settings_state *st, struct set_row *r);
bool set_hist_focus_search(struct settings_state *st);
bool set_hist_typing(const struct settings_state *st);
extern const struct set_custom SET_GRID_CUSTOM;
void set_hist_open_menu(struct settings_state *st, size_t row, const struct history_entry *e,
						double bx, double by);

struct set_hist_action {
	const char *label;
	set_toast_action fn;
};

size_t set_hist_actions(const struct history_entry *e, struct set_hist_action *out);
bool set_hist_view_shown(const struct settings_state *st);
bool set_hist_view_anchor(struct settings_state *st, size_t items, size_t *row, double *bx,
						  double *by);
void set_hist_view_draw(struct settings_state *st, cairo_t *cr, double w, double h);
bool set_hist_view_press(struct settings_state *st, double x, double y, uint32_t button,
						 bool pressed);
bool set_hist_view_motion(struct settings_state *st, double x, double y);
bool set_hist_view_key(struct settings_state *st, xkb_keysym_t sym);
const char *set_hist_name(const struct history_entry *e);
const struct history_entry *set_hist_find(struct settings_state *st, const char *id);
void set_hist_forget(struct settings_state *st, const char *id);
void set_hist_when(int64_t t, char *out, size_t n);

#endif
