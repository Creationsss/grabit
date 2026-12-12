// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "util/json_path.h"
#include "util/rect.h"
#include "wm/hyprland_internal.h"
#include "wm/ipc.h"
#include "wm/wm.h"

#include <stdlib.h>
#include <string.h>

struct active_ws {
	int64_t id;
	char name[64];
	bool is_special;
};

static bool ws_name_is_special(const char *n) {
	return n && (strcmp(n, "special") == 0 || strncmp(n, "special:", 8) == 0);
}

static struct active_ws *collect_active_ws(struct json_object *root, size_t *n_out) {
	size_t n = json_object_array_length(root);
	struct active_ws *wss = calloc(n * 2 + 1, sizeof *wss);
	if (!wss) return NULL;
	size_t k = 0;
	for (size_t i = 0; i < n; i++) {
		struct json_object *mon = json_object_array_get_idx(root, i);
		if (!mon) continue;
		static const char *const FIELDS[] = {"activeWorkspace", "specialWorkspace"};
		for (size_t f = 0; f < sizeof FIELDS / sizeof FIELDS[0]; f++) {
			struct json_object *ws = NULL;
			if (!json_object_object_get_ex(mon, FIELDS[f], &ws)) continue;
			struct json_object *idobj = NULL, *nameobj = NULL;
			int64_t ws_id = 0;
			if (json_object_object_get_ex(ws, "id", &idobj))
				ws_id = json_object_get_int64(idobj);
			const char *ws_name = NULL;
			if (json_object_object_get_ex(ws, "name", &nameobj))
				ws_name = json_object_get_string(nameobj);

			if (ws_id == 0 && (!ws_name || !ws_name[0])) continue;

			wss[k].id = ws_id;
			if (ws_name) {
				size_t len = strlen(ws_name);
				if (len < sizeof wss[k].name) memcpy(wss[k].name, ws_name, len + 1);
			}
			wss[k].is_special =
				(f == 1) || (ws_id < 0) || ws_name_is_special(ws_name);
			k++;
		}
	}
	*n_out = k;
	return wss;
}

static bool ws_is_active(int64_t ws_id, const char *ws_name, const struct active_ws *active, size_t n, bool *out_is_special) {
	for (size_t i = 0; i < n; i++) {
		bool match = false;
		if (ws_id != 0 && active[i].id != 0 && active[i].id == ws_id)
			match = true;
		else if (ws_name && ws_name[0] && active[i].name[0] && strcmp(active[i].name, ws_name) == 0)
			match = true;

		if (match) {
			if (out_is_special) *out_is_special = active[i].is_special;
			return true;
		}
	}
	return false;
}

enum client_tier {
	TIER_TILED = 0,
	TIER_FLOATING = 1,
	TIER_FULLSCREEN = 2,
	TIER_SPECIAL_TILED = 3,
	TIER_SPECIAL_FLOATING = 4,
	TIER_PINNED = 5,
};

struct hypr_client_item {
	struct wm_window w;
	enum client_tier tier;
	int64_t focus_id;
	uint64_t area;
	size_t orig_idx;
};

static int client_cmp(const void *pa, const void *pb) {
	const struct hypr_client_item *a = pa;
	const struct hypr_client_item *b = pb;

	if (a->tier != b->tier)
		return (a->tier < b->tier) ? -1 : 1;

	if (a->focus_id >= 0 && b->focus_id >= 0 && a->focus_id != b->focus_id)
		return (a->focus_id > b->focus_id) ? -1 : 1;
	if (a->focus_id >= 0 && b->focus_id < 0) return 1;
	if (a->focus_id < 0 && b->focus_id >= 0) return -1;

	if (a->area != b->area)
		return (a->area > b->area) ? -1 : 1;

	if (a->orig_idx != b->orig_idx)
		return (a->orig_idx < b->orig_idx) ? -1 : 1;

	return 0;
}

static bool client_ignored(struct json_object *c) {
	if (gwm_snap_ignored(c, "class")) return true;
	struct json_object *tags = NULL;
	if (!json_object_object_get_ex(c, "tags", &tags) ||
		json_object_get_type(tags) != json_type_array)
		return false;
	size_t n = json_object_array_length(tags);
	for (size_t i = 0; i < n; i++) {
		const char *t = json_object_get_string(json_object_array_get_idx(tags, i));
		if (t && (strcmp(t, "grabit-ignore") == 0 || strcmp(t, "grabit-ignore*") == 0))
			return true;
	}
	return false;
}

static int grabit_hyprland_clients(struct json_object *mons, struct wm_window **out,
								   size_t *n_out) {
	*out = NULL;
	*n_out = 0;

	size_t n_active = 0;
	struct active_ws *active = collect_active_ws(mons, &n_active);
	if (!active) return -1;

	struct json_object *root = NULL;
	if (ghypr_query("j/clients", json_type_array, &root) != 0) {
		free(active);
		return -1;
	}

	size_t n = json_object_array_length(root);
	struct hypr_client_item *items = calloc(n + 1, sizeof *items);
	if (!items) {
		free(active);
		json_object_put(root);
		return -1;
	}

	size_t k = 0;
	for (size_t i = 0; i < n; i++) {
		struct json_object *c = json_object_array_get_idx(root, i);
		if (!c || json_object_get_type(c) != json_type_object) continue;

		struct json_object *o = NULL;
		if (grabit_json_get_bool(c, "hidden")) continue;
		if (json_object_object_get_ex(c, "mapped", &o) &&
			!json_object_get_boolean(o)) continue;
		if (client_ignored(c)) continue;

		bool is_pinned = grabit_json_get_bool(c, "pinned");

		struct json_object *ws = NULL;
		int64_t wid_val = 0;
		const char *wname_val = NULL;
		if (json_object_object_get_ex(c, "workspace", &ws) &&
			json_object_get_type(ws) == json_type_object) {
			struct json_object *wid = NULL, *wname = NULL;
			if (json_object_object_get_ex(ws, "id", &wid))
				wid_val = json_object_get_int64(wid);
			if (json_object_object_get_ex(ws, "name", &wname))
				wname_val = json_object_get_string(wname);
		}

		bool ws_active_special = false;
		bool active_window = is_pinned || ws_is_active(wid_val, wname_val, active, n_active, &ws_active_special);
		if (!active_window) continue;

		struct rect r;
		if (!ghypr_client_rect(c, &r)) continue;

		bool floating = grabit_json_get_bool(c, "floating");

		int64_t focus_id = -1;
		if (json_object_object_get_ex(c, "focusHistoryID", &o))
			focus_id = json_object_get_int64(o);

		bool is_special =
			ws_active_special || (wid_val < 0) || ws_name_is_special(wname_val);

		enum client_tier tier;
		if (is_pinned)
			tier = TIER_PINNED;
		else if (is_special)
			tier = floating ? TIER_SPECIAL_FLOATING : TIER_SPECIAL_TILED;
		else if (ghypr_client_fullscreen(c))
			tier = TIER_FULLSCREEN;
		else if (floating)
			tier = TIER_FLOATING;
		else
			tier = TIER_TILED;

		items[k++] = (struct hypr_client_item){
			.w = {r, grabit_json_get_string(c, "class"), grabit_json_get_string(c, "title")},
			.tier = tier,
			.focus_id = focus_id,
			.area = (uint64_t)r.w * (uint64_t)r.h,
			.orig_idx = i,
		};
	}

	free(active);
	json_object_put(root);

	if (k > 1)
		qsort(items, k, sizeof *items, client_cmp);

	struct wm_window *arr = calloc(k + 1, sizeof *arr);
	if (!arr) {
		for (size_t i = 0; i < k; i++)
			grabit_wm_window_clear(&items[i].w);
		free(items);
		return -1;
	}
	size_t u = 0;
	for (size_t i = 0; i < k; i++) {
		bool dup = false;
		for (size_t j = i + 1; j < k && !dup; j++)
			dup = rect_equal(items[i].w.r, items[j].w.r);
		if (dup)
			grabit_wm_window_clear(&items[i].w);
		else
			arr[u++] = items[i].w;
	}
	free(items);
	*out = arr;
	*n_out = u;
	return 0;
}

static struct wm_window *take_wins(struct wm_window *dst, struct wm_window *src, size_t n) {
	if (n) memcpy(dst, src, n * sizeof *dst);
	free(src);
	return dst + n;
}

int ghypr_windows(struct wm_window **out, size_t *n_out) {
	struct json_object *mons = NULL;
	if (ghypr_query("j/monitors", json_type_array, &mons) != 0) return -1;

	struct wm_window *clients = NULL, *below = NULL, *above = NULL;
	size_t n_clients = 0, n_below = 0, n_above = 0;
	if (grabit_hyprland_clients(mons, &clients, &n_clients) != 0) {
		json_object_put(mons);
		return -1;
	}
	(void)grabit_hyprland_layers(mons, &below, &n_below, &above, &n_above);
	json_object_put(mons);

	size_t n = n_below + n_clients + n_above;
	struct wm_window *arr = calloc(n + 1, sizeof *arr);
	if (!arr) {
		grabit_wm_windows_free(below, n_below);
		grabit_wm_windows_free(clients, n_clients);
		grabit_wm_windows_free(above, n_above);
		return -1;
	}
	struct wm_window *p = take_wins(arr, below, n_below);
	p = take_wins(p, clients, n_clients);
	take_wins(p, above, n_above);

	*out = arr;
	*n_out = n;
	return 0;
}
