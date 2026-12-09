// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "util/json_path.h"
#include "util/rect.h"
#include "util/util.h"
#include "wm/hyprland_internal.h"
#include "wm/ipc.h"

#include <math.h>
#include <stdlib.h>

static char *socket_path(void) {
	const char *his = getenv("HYPRLAND_INSTANCE_SIGNATURE");
	const char *xdg = getenv("XDG_RUNTIME_DIR");
	if (!his || !his[0] || !xdg || !xdg[0]) return NULL;
	char *path = NULL;
	if (grabit_xasprintf(&path, "%s/hypr/%s/.socket.sock", xdg, his) != 0) return NULL;
	return path;
}

static bool present(void) {
	char *path = socket_path();
	bool ok = gwm_sock_exists(path);
	free(path);
	return ok;
}

int ghypr_query(const char *cmd, enum json_type type, struct json_object **root_out) {
	char *path = socket_path();
	int rc = path ? gwm_ipc_query(path, cmd, root_out) : -1;
	free(path);
	return gwm_ipc_typed(rc, root_out, type);
}

static int query_object(const char *cmd, struct json_object **root_out) {
	return ghypr_query(cmd, json_type_object, root_out);
}

bool ghypr_client_rect(struct json_object *c, struct rect *out) {
	double x, y, w, h;
	if (!grabit_json_pair(c, "at", &x, &y)) return false;
	if (!grabit_json_pair(c, "size", &w, &h)) return false;
	if (w < 1 || h < 1) return false;
	*out = (struct rect){.x = (int32_t)lround(x), .y = (int32_t)lround(y), .w = (int32_t)lround(w), .h = (int32_t)lround(h)};
	return true;
}

bool ghypr_client_fullscreen(struct json_object *c) {
	struct json_object *fs = NULL;
	if (!json_object_object_get_ex(c, "fullscreen", &fs)) return false;
	if (json_object_get_type(fs) == json_type_boolean) return json_object_get_boolean(fs);
	return (json_object_get_int64(fs) & 2) != 0;
}

static int active_window(char **class_out, char **title_out) {
	struct json_object *root = NULL;
	if (query_object("j/activewindow", &root) != 0) return -1;
	return gwm_window_names(root, root, "class", class_out, title_out);
}

static int active_window_rect(struct rect *out) {
	struct json_object *root = NULL;
	if (query_object("j/activewindow", &root) != 0) return -1;
	int rc = ghypr_client_rect(root, out) ? 0 : -1;
	json_object_put(root);
	return rc;
}

struct client_state {
	struct rect r;
	bool full;
};

static struct client_state *g_clients;
static size_t g_n_clients;
static bool g_clients_loaded;

static void load_clients(void) {
	if (g_clients_loaded) return;
	g_clients_loaded = true;
	struct json_object *root = NULL;
	if (ghypr_query("j/clients", json_type_array, &root) != 0) return;
	size_t n = json_object_array_length(root);
	g_clients = calloc(n ? n : 1, sizeof *g_clients);
	for (size_t i = 0; g_clients && i < n; i++) {
		struct json_object *c = json_object_array_get_idx(root, i);
		struct rect r;
		if (!ghypr_client_rect(c, &r)) continue;
		g_clients[g_n_clients++] = (struct client_state){r, ghypr_client_fullscreen(c)};
	}
	json_object_put(root);
}

static bool target_is_decorated(const struct rect *win) {
	if (!win) return true;
	load_clients();
	for (size_t i = 0; i < g_n_clients; i++)
		if (rect_equal(g_clients[i].r, *win)) return !g_clients[i].full;
	return false;
}

static int decorated_option(const char *cmd, int *cached, const struct rect *win) {
	if (*cached < 0) {
		struct json_object *root = NULL;
		if (query_object(cmd, &root) != 0) return 0;
		struct json_object *val = NULL;
		*cached = 0;
		if (json_object_object_get_ex(root, "int", &val))
			*cached = json_object_get_int(val);
		if (*cached < 0) *cached = 0;
		json_object_put(root);
	}
	return *cached > 0 && target_is_decorated(win) ? *cached : 0;
}

static int window_radius(const struct rect *win) {
	static int cached = -1;
	return decorated_option("j/getoption decoration:rounding", &cached, win);
}

static int window_border(const struct rect *win) {
	static int cached = -1;
	return decorated_option("j/getoption general:border_size", &cached, win);
}

static int cursorpos(int32_t *x_out, int32_t *y_out) {
	struct json_object *root = NULL;
	if (query_object("j/cursorpos", &root) != 0) return -1;
	struct json_object *xo = NULL, *yo = NULL;
	int rc = -1;
	if (json_object_object_get_ex(root, "x", &xo) &&
		json_object_object_get_ex(root, "y", &yo)) {
		*x_out = (int32_t)json_object_get_int(xo);
		*y_out = (int32_t)json_object_get_int(yo);
		rc = 0;
	}
	json_object_put(root);
	return rc;
}

const struct wm_ops gwm_hyprland = {
	.name = "hyprland",
	.desktop = "Hyprland",
	.present = present,
	.active_window = active_window,
	.active_window_rect = active_window_rect,
	.windows = ghypr_windows,
	.cursorpos = cursorpos,
	.window_radius = window_radius,
	.window_border = window_border,
};
