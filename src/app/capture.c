// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app/args.h"
#include "capture/capture.h"
#include "capture/freeze.h"
#include "capture/region_plan.h"
#include "capture/save.h"
#include "config/config.h"
#include "region/edit_persist.h"
#include "region/region.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/rect.h"
#include "util/template.h"
#include "util/util.h"
#include "wl/wl.h"
#include "wm/wm.h"

#include "app/app.h"
#include "app/source_internal.h"

#include "app/exit.h"
#include "ui/cairo_util.h"

static int capture_wm_window(struct config *cfg, bool cursor,
							 const struct grabit_save_opts *opts, const char *path) {
	if (opts->format == GRABIT_FMT_PNG && !opts->preview_path &&
		opts->corner_radius <= 0)
		return grabit_wm_capture_active_window(cursor, path);

	char *tmp = paths_build_output(cfg, "grabit-window-%s-%r", ".png",
								   PATHS_DEST_TEMP, NULL);
	if (!tmp) return -1;

	int rc = -1;
	if (grabit_wm_capture_active_window(cursor, tmp) == 0) {
		cairo_surface_t *img = grabit_load_png_surface(tmp, "window capture");
		if (img) {
			struct grabit_save_opts scaled = *opts;
			struct rect win;
			if (scaled.corner_radius > 0 &&
				grabit_wm_active_window_rect(&win) == 0 && win.w > 0) {
				double ratio =
					(double)cairo_image_surface_get_width(img) / (double)win.w;
				if (ratio > 0)
					scaled.corner_radius = (int)lround(scaled.corner_radius * ratio);
			}
			if (scaled.corner_radius > 0 &&
				cairo_image_surface_get_format(img) != CAIRO_FORMAT_ARGB32) {
				cairo_surface_t *up = grabit_cairo_promote_argb32(img);
				if (up) {
					cairo_surface_destroy(img);
					img = up;
				}
			}
			rc = grabit_save_surface(img, &scaled, path);
			cairo_surface_destroy(img);
		}
	}

	(void)unlink(tmp);
	free(tmp);
	return rc;
}
struct path_builder {
	const struct args *a;
	struct config *cfg;
	enum action eff;
	bool *is_temp;
	const struct grabit_save_opts *opts;
	const struct template_ctx *name;
	bool existed;
};

static char *build_selected_path(void *ud, const struct region_snap *snap) {
	struct path_builder *b = ud;
	struct template_ctx ctx = *b->name;
	if (snap->snapped) {
		ctx.window_class = snap->window_class;
		ctx.window_title = snap->title;
	}
	return gapp_build_capture_path(b->a, b->cfg, b->eff, b->is_temp, &b->existed, b->opts, &ctx);
}

static char *capture_to_file(const struct args *a, struct config *cfg, enum action eff,
							 bool *is_temp, struct rect *out_rect, int *status,
							 const struct template_ctx *name) {
	*is_temp = false;
	if (status) *status = GRABIT_EXIT_FAIL;
	struct grabit_save_opts opts;
	if (gapp_resolve_save_opts(a, cfg, &opts) != 0) return NULL;

	struct grabit_wl_state s;
	if (!gapp_wl_connect(&s)) return gapp_fail_with(status, GRABIT_EXIT_UNSUPPORTED);
	if (!capture_require_available(&s)) {
		grabit_wl_finish(&s);
		gapp_notify_fail("No capture protocol", "this compositor supports none of the capture protocols grabit can use");
		return gapp_fail_with(status, GRABIT_EXIT_UNSUPPORTED);
	}

	struct rect forced_rect = {0, 0, 0, 0};
	const struct rect *forced = NULL;
	struct region_plan_req plan_req = {
		.fullscreen = a->fullscreen,
		.fullscreen_target = a->fullscreen_target,
		.window = a->window,
		.use_last = a->last_region,
	};
	enum region_plan plan = region_plan_resolve(&s, cfg, &plan_req, &forced_rect);
	if (a->window && plan == REGION_PLAN_FIXED)
		opts.corner_radius = region_window_outer_radius(cfg, &forced_rect);
	if (plan == REGION_PLAN_NO_MONITOR) {
		grabit_wl_finish(&s);
		gapp_notify_fail("Fullscreen failed", "no matching monitor");
		return NULL;
	}
	if (plan == REGION_PLAN_FIXED) forced = &forced_rect;

	const char *cursor_cfg = config_get(cfg, "capture.cursor");
	bool cursor = a->cursor || !cursor_cfg || strcmp(cursor_cfg, "false") != 0;
	grabit_sleep_secs(a->delay_secs);

	if (plan == REGION_PLAN_NO_WINDOW) {
		grabit_wl_finish(&s);
		bool existed;
		char *path = gapp_build_capture_path(a, cfg, eff, is_temp, &existed, &opts, name);
		if (!path) {
			gapp_notify_fail("Capture failed", "could not build output path");
			return NULL;
		}
		if (capture_wm_window(cfg, cursor, &opts, path) != 0) {
			log_error("--window: %s cannot capture the active window",
					  grabit_wm_current_name());
			return gapp_discard_capture(path, "Window capture failed", existed);
		}
		if (a->edit)
			log_warn("--window: %s rendered the window itself, so it was captured "
					 "without the editor",
					 grabit_wm_current_name());
		log_debug("captured window to %s", path);
		return path;
	}

	struct rect *mon_rects = NULL;
	size_t n_mon = 0;
	if (plan == REGION_PLAN_MONITOR_PICK)
		grabit_wl_monitor_rects(&s, &mon_rects, &n_mon);

	struct edit_choices ec = gapp_load_edit_choices(cfg);
	bool edit_dirty = false;

	struct rect got = {0};
	char *path = NULL;
	struct path_builder pb = {a, cfg, eff, is_temp, &opts, name, false};
	struct freeze_dest dest = {build_selected_path, &pb};
	int rc = grabit_freeze_capture(&s, cfg, &dest, &path, &opts, &got, a->edit,
								   a->edit && gapp_want_edit_window(a, cfg), cursor,
								   a->edit ? &ec.color : NULL,
								   a->edit ? &ec.width : NULL,
								   a->edit ? &ec.tool : NULL,
								   a->edit ? &edit_dirty : NULL,
								   forced, mon_rects, n_mon);
	grabit_wl_finish(&s);
	free(mon_rects);
	if (rc == 0 && out_rect) *out_rect = got;

	persist_capture_state(cfg, (a->edit && edit_dirty) ? &ec : NULL,
						  (rc == 0 && !a->fullscreen) ? &got : NULL);

	if (rc != 0) {
		(void)gapp_fail_with(status, rc == GRABIT_CAPTURE_CANCELLED ? GRABIT_EXIT_CANCELLED
																	: GRABIT_EXIT_FAIL);
		return gapp_discard_capture(path, rc == GRABIT_CAPTURE_CANCELLED ? NULL : "Capture failed",
									pb.existed);
	}

	log_debug("captured to %s", path);
	if (status) *status = GRABIT_EXIT_OK;
	return path;
}

char *gapp_capture_to_file(const struct args *a, struct config *cfg,
						   enum action eff, bool *is_temp, struct rect *out_rect,
						   int *status) {
	struct timespec started;
	clock_gettime(CLOCK_REALTIME, &started);
	char *focus_class = NULL, *focus_title = NULL;
	bool by_window = !a->out_path && paths_uses_window(cfg, a->filename_tpl);
	if (by_window) (void)grabit_wm_active_window(&focus_class, &focus_title);
	struct template_ctx name = {focus_class, focus_title, &started};
	char *path = capture_to_file(a, cfg, eff, is_temp, out_rect, status, &name);
	free(focus_class);
	free(focus_title);
	return path;
}
