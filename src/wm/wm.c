// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "wm/wm.h"

#include "util/util.h"
#include "wl/toplevel.h"
#include "wl/wl.h"
#include "wm/ipc.h"

#include <stdlib.h>

static const struct wm_ops NONE = {.name = "this compositor"};

static const struct wm_ops *wm_probe(void) {
	static const struct wm_ops *const BY_DESKTOP[] = {&gwm_niri, &gwm_sway, &gwm_hyprland};
	static const struct wm_ops *const BY_SOCKET[] = {&gwm_hyprland, &gwm_niri, &gwm_sway,
													 &gwm_umbriel, &gwm_aqueous};
	for (size_t i = 0; i < sizeof BY_DESKTOP / sizeof *BY_DESKTOP; i++)
		if (grabit_desktop_is(BY_DESKTOP[i]->desktop) && BY_DESKTOP[i]->present())
			return BY_DESKTOP[i];
	for (size_t i = 0; i < sizeof BY_SOCKET / sizeof *BY_SOCKET; i++)
		if (BY_SOCKET[i]->present()) return BY_SOCKET[i];
	return &NONE;
}

static const struct wm_ops *wm(void) {
	static const struct wm_ops *cached;
	if (!cached) cached = wm_probe();
	return cached;
}

const char *grabit_wm_current_name(void) {
	return wm()->name;
}

int grabit_wm_active_window(char **class_out, char **title_out) {
	if (wm()->active_window && wm()->active_window(class_out, title_out) == 0) return 0;
	return grabit_wl_active_toplevel(class_out, title_out);
}

int grabit_wm_active_window_rect(struct rect *out) {
	return wm()->active_window_rect ? wm()->active_window_rect(out) : -1;
}

int grabit_wm_window_radius(const struct rect *win) {
	return wm()->window_radius ? wm()->window_radius(win) : 0;
}

int grabit_wm_window_border(const struct rect *win) {
	return wm()->window_border ? wm()->window_border(win) : 0;
}

void grabit_wm_window_clear(struct wm_window *w) {
	free(w->window_class);
	free(w->title);
	w->window_class = w->title = NULL;
}

void grabit_wm_windows_free(struct wm_window *w, size_t n) {
	for (size_t i = 0; w && i < n; i++)
		grabit_wm_window_clear(&w[i]);
	free(w);
}

int grabit_wm_windows(const char *ignore, struct wm_window **out, size_t *n_out) {
	gwm_set_snap_ignore(ignore);
	*out = NULL;
	*n_out = 0;
	return wm()->windows ? wm()->windows(out, n_out) : -1;
}

struct grabit_output *grabit_wm_active_output(struct grabit_wl_state *s) {
	int32_t x, y;
	if (wm()->cursorpos) return wm()->cursorpos(&x, &y) == 0 ? grabit_wl_output_at(s, x, y) : NULL;
	char *name = wm()->focused_output ? wm()->focused_output() : NULL;
	if (!name) return NULL;
	struct grabit_output *go = grabit_wl_output_by_name(s, name);
	free(name);
	return go;
}

int grabit_wm_capture_active_window(bool cursor, const char *png_path) {
	return wm()->capture_active_window ? wm()->capture_active_window(cursor, png_path) : -1;
}
