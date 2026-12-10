// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_EVENTS_H
#define GRABIT_UI_SETTINGS_EVENTS_H

#include "ui/settings_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo/cairo.h>
#include <xkbcommon/xkbcommon.h>

void set_on_button(struct ui_window *w, double x, double y, uint32_t button, bool pressed);
void set_on_timer(struct ui_window *w);
void set_on_motion(struct ui_window *w, double x, double y);
void set_on_leave(struct ui_window *w);
void set_on_scroll(struct ui_window *w, double x, double y, double units);
bool set_on_key(struct ui_window *w, xkb_keysym_t sym, uint8_t mods);
void set_on_focus_lost(struct ui_window *w);
struct set_row *set_drop_row(struct settings_state *st, bool paste);
void set_on_drag(struct ui_window *w, bool over);
void set_on_drop(struct ui_window *w, const char *uri_list);
void set_open_actions(struct settings_state *st, size_t row, double bx, double by, char *arg);
void set_add_action(struct settings_state *st, const char *label, set_toast_action fn);
void set_dialog_open(struct settings_state *st, const char *title, const char *text, char *arg);
void set_confirm(struct settings_state *st, const char *skip_key, const char *title, const char *text,
				 const char *verb, set_toast_action fn, const char *arg);
void set_dialog_button(struct settings_state *st, const char *label, bool danger,
					   set_toast_action fn);
void set_dialog_draw(struct settings_state *st, cairo_t *cr, double width, double height);
bool set_dialog_press(struct settings_state *st, double x, double y, uint32_t button,
					  bool pressed);
bool set_dialog_motion(struct settings_state *st, double x, double y);
bool set_dialog_key(struct settings_state *st, xkb_keysym_t sym, uint8_t mods);
void set_capture_start(struct settings_state *st, struct set_row *r);
void set_capture_end(struct settings_state *st, bool save);
bool set_capture_key(struct settings_state *st, xkb_keysym_t sym, uint8_t mods);
bool set_capture_button(struct settings_state *st, uint32_t button, bool pressed);

#endif
