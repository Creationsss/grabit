// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "app/args.h"
#include "capture/capture.h"
#include "capture/freeze.h"
#include "capture/save.h"
#include "config/config.h"
#include "notify/notify.h"
#include "region/edit_persist.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/template.h"
#include "util/util.h"
#include "wl/wl.h"

#include "app/app.h"
#include "app/source_internal.h"

#include "app/exit.h"
#include "capture/edit_file.h"

static char g_tmpfile_path[4096] = {0};

static void register_tmpfile(const char *path) {
	if (path) snprintf(g_tmpfile_path, sizeof g_tmpfile_path, "%s", path);
}

void gapp_unlink_tmpfile(void) {
	if (g_tmpfile_path[0]) unlink(g_tmpfile_path);
}

void gapp_clear_tmpfile(void) {
	g_tmpfile_path[0] = 0;
}

void gapp_notify_fail(const char *summary, const char *body) {
	notify_send(&(struct notify_opts){.summary = summary, .body = body, .force = true});
}

bool gapp_wl_connect(struct grabit_wl_state *s) {
	if (grabit_wl_init(s) == 0) return true;
	gapp_notify_fail("Cannot reach the compositor", "grabit needs a running wayland session");
	return false;
}

char *gapp_fail_with(int *status, int code) {
	if (status) *status = code;
	return NULL;
}

char *gapp_discard_capture(char *path, const char *summary, bool keep) {
	if (path && !keep) unlink(path);
	gapp_clear_tmpfile();
	free(path);
	if (summary)
		gapp_notify_fail(summary, NULL);
	return NULL;
}

struct edit_choices gapp_load_edit_choices(struct config *cfg) {
	return (struct edit_choices){
		edit_color_from_str(config_get(cfg, "edit.color")),
		edit_width_from_str(config_get(cfg, "edit.width")),
		edit_tool_from_str(config_get(cfg, "edit.tool")),
	};
}

bool gapp_want_edit_window(const struct args *a, struct config *cfg) {
	if (a->edit_window) return true;
	if (a->edit_overlay) return false;
	const char *m = config_get(cfg, "edit.mode");
	return m && strcmp(m, "window") == 0;
}

char *gapp_build_capture_path(const struct args *a, struct config *cfg,
							  enum action eff, bool *is_temp, bool *existed,
							  const struct grabit_save_opts *opts,
							  const struct template_ctx *name) {
	*existed = false;
	bool save;
	if (eff == ACTION_OUTPUT) {
		save = true;
	} else if (eff == ACTION_OCR) {
		save = false;
	} else {
		save = config_also_save(cfg);
	}
	*is_temp = !save;
	char *path;
	if (a->out_path) {
		path = paths_output_at(a->out_path);
		*existed = !*is_temp && path && access(path, F_OK) == 0;
	} else {
		enum paths_dest dest = save ? PATHS_DEST_PICTURES : PATHS_DEST_TEMP;
		const char *ext = grabit_format_extension(opts->format);
		path = paths_build_output(cfg, a->filename_tpl, ext, dest, name);
	}
	if (path && *is_temp) register_tmpfile(path);
	return path;
}

char *gapp_acquire_source(const struct args *a, struct config *cfg,
						  enum action eff, bool *is_temp, struct rect *out_rect,
						  int *status) {
	*is_temp = false;
	if (status) *status = GRABIT_EXIT_FAIL;
	if (a->file) {
		if (!a->edit) {
			char *path = strdup(a->file);
			if (!path) return gapp_fail_with(status, GRABIT_EXIT_FAIL);
			if (status) *status = GRABIT_EXIT_OK;
			return path;
		}
		struct grabit_save_opts opts;
		if (gapp_resolve_save_opts(a, cfg, &opts) != 0) return NULL;
		bool existed;
		char *path = gapp_build_capture_path(a, cfg, eff, is_temp, &existed, &opts, NULL);
		if (!path) return NULL;

		struct edit_choices ec = gapp_load_edit_choices(cfg);
		bool edit_dirty = false;
		int rc = gapp_edit_image_file(cfg, a->file, &opts, path, gapp_want_edit_window(a, cfg),
									  &ec.color, &ec.width, &ec.tool, &edit_dirty, out_rect);
		persist_capture_state(cfg, edit_dirty ? &ec : NULL, NULL);
		if (rc != 0) {
			(void)gapp_fail_with(status, rc == GRABIT_CAPTURE_CANCELLED
											 ? GRABIT_EXIT_CANCELLED
											 : GRABIT_EXIT_FAIL);
			if (grabit_same_file(path, a->file)) {
				gapp_clear_tmpfile();
				free(path);
				return NULL;
			}
			return gapp_discard_capture(path, rc == GRABIT_CAPTURE_CANCELLED ? NULL : "Edit failed",
										existed);
		}
		if (status) *status = GRABIT_EXIT_OK;
		return path;
	}
	return gapp_capture_to_file(a, cfg, eff, is_temp, out_rect, status);
}

void gapp_release_source(char *path, bool is_temp) {
	if (is_temp) {
		unlink(path);
		gapp_clear_tmpfile();
	}
	free(path);
}
