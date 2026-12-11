// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_VIEW_H
#define GRABIT_UI_SETTINGS_VIEW_H

#include "ui/settings/internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo/cairo.h>

double set_sidebar_w(double window_w);
double set_ui_scale(const struct settings_state *st);
void set_layout(struct settings_state *st);
double set_body_x(const struct settings_state *st);
double set_body_w(const struct settings_state *st);
bool set_part_rect(struct settings_state *st, const struct set_row *r, enum set_part part,
				   struct set_rect *out);
size_t set_row_at(struct settings_state *st, double y);
enum set_part set_part_at(struct settings_state *st, const struct set_row *r, double x,
						  double y);
bool set_rect_contains(const struct set_rect *r, double x, double y);
double set_content_h(struct settings_state *st);
size_t set_side_hit(const struct settings_state *st, double x, double y);
double set_side_row_y(const struct settings_state *st, size_t i);
const char *set_tip_text(struct settings_state *st, size_t row, enum set_part part);
bool set_tip_visible(const struct settings_state *st);
size_t set_popup_count(struct settings_state *st);
size_t set_popup_choice(const struct settings_state *st, size_t i);
bool set_popup_filtered(struct settings_state *st);
void set_popup_refilter(struct settings_state *st);
bool set_popup_enabled(struct settings_state *st, size_t i);
bool set_popup_rect(struct settings_state *st, struct set_rect *out, size_t *visible);
size_t set_popup_item_at(struct settings_state *st, double bx, double by);
bool set_popup_sync(struct settings_state *st, struct set_rect *outer, struct set_rect *list);
bool set_row_has_icons(const struct set_row *r);
void set_icons_start(struct settings_state *st);
bool set_icons_ensure(struct settings_state *st, struct set_row *r, bool block);
bool set_icons_poll(struct settings_state *st);
cairo_surface_t *set_icon(struct settings_state *st, const char *name, int px);
void set_icons_free(struct settings_state *st);
void set_draw(struct ui_window *w, cairo_t *cr, double width, double height);
double set_draw_chip(cairo_t *cr, double x, double cy, const char *text, double size, bool accent, double *base);
void set_draw_icon(struct settings_state *st, cairo_t *cr, const char *name, double x, double cy);
size_t set_wrap(cairo_t *cr, const char *text, double max_w, double size, char lines[][160], size_t max_lines);
void set_focus_ring(cairo_t *cr, const struct set_rect *c);
void set_draw_selection(cairo_t *cr, double x, double y, double w, double h, bool sel, bool hot,
						double hover_alpha);
void set_draw_controls(struct settings_state *st, cairo_t *cr, size_t i, struct set_row *r,
					   bool active, bool focused);
void set_draw_reset(struct settings_state *st, cairo_t *cr, size_t i, const struct set_row *r,
					bool active);
void set_draw_sidebar(struct settings_state *st, cairo_t *cr, double sw, double h);
void set_draw_popup(struct settings_state *st, cairo_t *cr);
void set_draw_tip(struct settings_state *st, cairo_t *cr);
void set_draw_toast(struct settings_state *st, cairo_t *cr, double height);
void set_draw_drop_overlay(struct settings_state *st, cairo_t *cr, double w, double h);
double set_legend_y(const struct settings_state *st, double h);
double set_legend_h(void);

#endif
