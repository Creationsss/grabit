// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_WM_HYPRLAND_INTERNAL_H
#define GRABIT_WM_HYPRLAND_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>

#include <json-c/json.h>

struct rect;
struct wm_window;

int ghypr_query(const char *cmd, enum json_type type, struct json_object **root_out);
bool ghypr_client_rect(struct json_object *c, struct rect *out);
bool ghypr_client_fullscreen(struct json_object *c);
int ghypr_windows(struct wm_window **out, size_t *n_out);
int grabit_hyprland_layers(struct json_object *mons, struct wm_window **below_out,
						   size_t *n_below_out,
						   struct wm_window **above_out, size_t *n_above_out);

#endif
