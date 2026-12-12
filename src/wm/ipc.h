// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_WM_IPC_H
#define GRABIT_WM_IPC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WM_IPC_TIMEOUT_MS 2000

struct json_object;
struct rect;
struct wm_window;

struct wm_ops {
	const char *name;
	const char *desktop;
	bool (*present)(void);
	int (*active_window)(char **class_out, char **title_out);
	int (*active_window_rect)(struct rect *out);
	int (*windows)(struct wm_window **out, size_t *n_out);
	char *(*focused_output)(void);
	int (*cursorpos)(int32_t *x_out, int32_t *y_out);
	int (*window_radius)(const struct rect *win);
	int (*window_border)(const struct rect *win);
	int (*capture_active_window)(bool cursor, const char *png_path);
};

extern const struct wm_ops gwm_hyprland, gwm_niri, gwm_sway, gwm_umbriel, gwm_aqueous;

int64_t gwm_ipc_deadline(int ms);

int gwm_ipc_query(const char *path, const char *req,
				  struct json_object **root_out);

int gwm_ipc_open(const char *path);

int gwm_ipc_line(int fd, const char *req, int64_t deadline,
				 struct json_object **root_out);

void gwm_set_snap_ignore(const char *classes);
bool gwm_sock_exists(const char *path);
bool gwm_snap_ignored(struct json_object *win, const char *key);
bool gwm_json_rect(struct json_object *o, const char *const keys[4], struct rect *out);
const char *gwm_json_str(struct json_object *o, const char *key);

int gwm_ipc_typed(int rc, struct json_object **root_out, int want);
int gwm_window_names(struct json_object *root, struct json_object *win, const char *class_key,
					 char **class_out, char **title_out);

int gwm_ipc_query_i3(const char *path, uint32_t type,
					 struct json_object **root_out);

#endif
