// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "util/json_path.h"
#include "util/rect.h"
#include "wm/hyprland_internal.h"
#include "wm/ipc.h"
#include "wm/wm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double num(struct json_object *obj, const char *key, double fallback) {
	struct json_object *o = NULL;
	return json_object_object_get_ex(obj, key, &o) ? json_object_get_double(o) : fallback;
}

static bool monitor_rect(struct json_object *mons, const char *name, struct rect *out) {
	size_t n = json_object_array_length(mons);
	for (size_t i = 0; i < n; i++) {
		struct json_object *m = json_object_array_get_idx(mons, i), *o = NULL;
		if (!json_object_object_get_ex(m, "name", &o) ||
			strcmp(json_object_get_string(o), name) != 0)
			continue;
		double scale = num(m, "scale", 1), w = num(m, "width", 0), h = num(m, "height", 0);
		if (scale <= 0) return false;
		bool rotated = ((int)num(m, "transform", 0) & 1) != 0;
		*out = (struct rect){.x = (int32_t)lround(num(m, "x", 0)),
							 .y = (int32_t)lround(num(m, "y", 0)),
							 .w = (int32_t)lround((rotated ? h : w) / scale),
							 .h = (int32_t)lround((rotated ? w : h) / scale)};
		return out->w > 0 && out->h > 0;
	}
	return false;
}
static bool layer_rect(struct json_object *s, struct rect *out) {
	if (!s || json_object_get_type(s) != json_type_object) return false;
	struct json_object *o = NULL;
	if (json_object_object_get_ex(s, "namespace", &o)) {
		const char *ns = json_object_get_string(o);
		if (ns && strncmp(ns, "grabit-", 7) == 0) return false;
	}
	if (gwm_snap_ignored(s, "namespace")) return false;
	if (json_object_object_get_ex(s, "alpha", &o) && json_object_get_double(o) <= 0)
		return false;
	static const char *const keys[4] = {"x", "y", "w", "h"};
	return gwm_json_rect(s, keys, out);
}

static int push_win(struct wm_window **arr, size_t *n, size_t *cap, struct wm_window w) {
	if (*n == *cap) {
		size_t grown_cap = *cap ? *cap * 2 : 8;
		struct wm_window *grown = realloc(*arr, grown_cap * sizeof **arr);
		if (!grown) {
			grabit_wm_window_clear(&w);
			return -1;
		}
		*arr = grown;
		*cap = grown_cap;
	}
	(*arr)[(*n)++] = w;
	return 0;
}

int grabit_hyprland_layers(struct json_object *mons, struct wm_window **below_out,
						   size_t *n_below_out,
						   struct wm_window **above_out, size_t *n_above_out) {
	*below_out = NULL;
	*n_below_out = 0;
	*above_out = NULL;
	*n_above_out = 0;
	struct json_object *root = NULL;
	if (ghypr_query("j/layers", json_type_object, &root) != 0) return -1;

	struct wm_window *below = NULL, *above = NULL;
	size_t n_below = 0, cap_below = 0, n_above = 0, cap_above = 0;
	int rc = 0;

	json_object_object_foreach(root, oname, oval) {
		struct rect mon;
		bool have_mon = monitor_rect(mons, oname, &mon);
		struct json_object *levels = NULL;
		if (!json_object_object_get_ex(oval, "levels", &levels)) continue;
		json_object_object_foreach(levels, lvl, surfaces) {
			bool over = strcmp(lvl, "2") == 0 || strcmp(lvl, "3") == 0;
			if (!over && strcmp(lvl, "1") != 0) continue;
			if (json_object_get_type(surfaces) != json_type_array) continue;
			size_t n = json_object_array_length(surfaces);
			for (size_t i = 0; i < n; i++) {
				struct json_object *surface = json_object_array_get_idx(surfaces, i);
				struct rect r;
				if (!layer_rect(surface, &r)) continue;
				if (have_mon && rect_equal(rect_intersect(rect_inflate(r, 1), mon), mon)) continue;
				struct wm_window w = {r, grabit_json_get_string(surface, "namespace"), NULL};
				rc = over ? push_win(&above, &n_above, &cap_above, w)
						  : push_win(&below, &n_below, &cap_below, w);
				if (rc != 0) goto done;
			}
		}
	}

done:
	json_object_put(root);
	if (rc != 0) {
		grabit_wm_windows_free(below, n_below);
		grabit_wm_windows_free(above, n_above);
		return -1;
	}
	*below_out = below;
	*n_below_out = n_below;
	*above_out = above;
	*n_above_out = n_above;
	return 0;
}
