// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "util/json_path.h"
#include "util/log.h"
#include "util/rect.h"
#include "util/util.h"
#include "wm/ipc.h"
#include "wm/niri_internal.h"
#include "wm/wm.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <json-c/json.h>

#define NIRI_SCREENSHOT_TIMEOUT_MS 8000

static bool present(void) {
	return gwm_sock_exists(getenv("NIRI_SOCKET"));
}

static struct json_object *unwrap(struct json_object *root, const char *variant) {
	struct json_object *ok = NULL;
	if (!json_object_object_get_ex(root, "Ok", &ok)) {
		struct json_object *err = NULL;
		if (json_object_object_get_ex(root, "Err", &err))
			log_debug("niri: %s", json_object_get_string(err));
		return NULL;
	}
	if (!variant) return ok;
	struct json_object *inner = NULL;
	if (!json_object_object_get_ex(ok, variant, &inner)) return NULL;
	return json_object_get_type(inner) == json_type_null ? NULL : inner;
}

int gniri_request(const char *req, const char *variant, enum json_type want,
				  struct json_object **root_out, struct json_object **inner_out) {
	*root_out = NULL;
	*inner_out = NULL;
	if (gwm_ipc_query(getenv("NIRI_SOCKET"), req, root_out) != 0) return -1;
	struct json_object *inner = unwrap(*root_out, variant);
	if (!inner || json_object_get_type(inner) != want) {
		json_object_put(*root_out);
		*root_out = NULL;
		return -1;
	}
	*inner_out = inner;
	return 0;
}

static int active_window(char **class_out, char **title_out) {
	struct json_object *root = NULL, *win = NULL;
	if (gniri_request("\"FocusedWindow\"\n", "FocusedWindow", json_type_object, &root, &win) != 0) return -1;
	return gwm_window_names(root, win, "app_id", class_out, title_out);
}

static char *focused_output(void) {
	struct json_object *root = NULL, *out = NULL;
	if (gniri_request("\"FocusedOutput\"\n", "FocusedOutput", json_type_object, &root, &out) != 0) return NULL;
	char *name = grabit_json_get_string(out, "name");
	json_object_put(root);
	return name;
}

static char *screenshot_request(bool cursor, const char *png_path) {
	struct json_object *p = json_object_new_string(png_path);
	if (!p) return NULL;
	char *req = NULL;
	if (grabit_xasprintf(&req,
						 "{\"Action\":{\"ScreenshotWindow\":{\"id\":null,"
						 "\"write_to_disk\":true,\"show_pointer\":%s,\"path\":%s}}}\n",
						 cursor ? "true" : "false",
						 json_object_to_json_string(p)) != 0)
		req = NULL;
	json_object_put(p);
	return req;
}

static int wait_for_file(const char *path, int64_t deadline) {
	off_t last = -1;
	int stable = 0;
	while (gwm_ipc_deadline(0) < deadline) {
		struct stat st;
		if (stat(path, &st) == 0 && st.st_size > 0) {
			if (st.st_size == last) {
				if (++stable >= 2) return 0;
			} else {
				stable = 0;
				last = st.st_size;
			}
		}
		struct timespec ts = {.tv_sec = 0, .tv_nsec = 40000000};
		nanosleep(&ts, NULL);
	}
	return -1;
}

static int capture_active_window(bool cursor, const char *png_path) {
	const char *sock = getenv("NIRI_SOCKET");
	if (!sock || !sock[0] || !png_path || png_path[0] != '/') return -1;

	char *req = screenshot_request(cursor, png_path);
	if (!req) return -1;

	(void)unlink(png_path);

	struct json_object *reply = NULL;
	int rc = -1;
	if (gwm_ipc_query(sock, req, &reply) != 0) {
		log_error("niri: screenshot-window request failed");
	} else {
		if (!unwrap(reply, NULL)) {
			log_error("niri: screenshot-window action was rejected");
		} else {
			rc = wait_for_file(png_path,
							   gwm_ipc_deadline(NIRI_SCREENSHOT_TIMEOUT_MS));
			if (rc != 0)
				log_error("niri: the window screenshot never appeared");
		}
		json_object_put(reply);
	}
	free(req);
	return rc;
}

const struct wm_ops gwm_niri = {
	.name = "niri",
	.desktop = "niri",
	.present = present,
	.active_window = active_window,
	.active_window_rect = gniri_active_window_rect,
	.windows = gniri_windows,
	.focused_output = focused_output,
	.capture_active_window = capture_active_window,
};
