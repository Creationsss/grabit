// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_WM_NIRI_INTERNAL_H
#define GRABIT_WM_NIRI_INTERNAL_H

#include <stddef.h>

#include <json-c/json.h>

struct rect;
struct wm_window;

int gniri_request(const char *req, const char *variant, enum json_type want,
				  struct json_object **root_out, struct json_object **inner_out);
int gniri_active_window_rect(struct rect *out);
int gniri_windows(struct wm_window **out, size_t *n_out);

#endif
