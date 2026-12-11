// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "app/args.h"
#include "capture/preview.h"
#include "capture/save.h"
#include "config/config.h"
#include "pin/pin.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"

#include "app/app.h"
#include "app/source_internal.h"

static char *g_preview_png;
static bool preview_enabled(struct config *cfg) {
	return config_get_bool(cfg, "preview.enabled", false);
}

static int preview_width(struct config *cfg) {
	return config_get_int_clamp(cfg, "preview.size", 300, 100, 800);
}

static char *preview_temp_path(void) {
	char name[64];
	snprintf(name, sizeof name, "preview-%d.png", (int)getpid());
	return paths_temp_file(name);
}

void gapp_maybe_show_preview(struct config *cfg, const char *image_path,
							 const char *caption, const char *click_open) {
	if (!image_path) return;
	if (!preview_enabled(cfg)) return;

	bool prerendered = g_preview_png && access(g_preview_png, R_OK) == 0;
	char *png_path = prerendered ? g_preview_png : preview_temp_path();
	if (!png_path) return;

	int width = preview_width(cfg);
	const char *pos = config_get(cfg, "preview.position");
	if (!pos) pos = "bottom-right";

	if (prerendered || capture_preview_png(image_path, width, png_path) == 0) {
		struct pin_show_opts opts = {
			.dismiss_secs = config_get_int_clamp(cfg, "preview.dismiss_secs", 5, 0, 600),
			.position = pos,
			.output_name = config_get(cfg, "preview.output"),
			.hover_caption = caption,
			.click_open = click_open,
		};
		pin_spawn_show(png_path, &opts);
	}
	(void)unlink(png_path);
	if (png_path == g_preview_png) {
		free(g_preview_png);
		g_preview_png = NULL;
	} else {
		free(png_path);
	}
}

int gapp_resolve_save_opts(const struct args *a, struct config *cfg,
						   struct grabit_save_opts *out) {
	*out = (struct grabit_save_opts){0};
	const char *fmt_name = a->format;
	if (!fmt_name) fmt_name = config_get(cfg, "format");
	if (!fmt_name) fmt_name = "png";
	if (grabit_format_from_name(fmt_name, &out->format) != 0) {
		log_error("unknown format `%s` (expected png|jpeg|webp)", fmt_name);
		return -1;
	}
	if (a->out_path && !a->format) {
		const char *dot = strrchr(grabit_basename(a->out_path), '.');
		enum grabit_image_format from_ext;
		if (dot && grabit_format_from_name(dot + 1, &from_ext) == 0)
			out->format = from_ext;
		else if (dot)
			log_warn("-o %s: unknown extension `%s`; writing %s", a->out_path, dot + 1,
					 grabit_format_extension(out->format) + 1);
	}
	out->png_level = config_get_int_clamp(cfg, "png.level", 1, 0, 9);
	if (preview_enabled(cfg)) {
		free(g_preview_png);
		g_preview_png = preview_temp_path();
		if (g_preview_png) (void)unlink(g_preview_png);
		out->preview_path = g_preview_png;
		out->preview_width = preview_width(cfg);
	}
	out->jpeg_quality = config_get_int_clamp(cfg, "jpeg.quality", 90, 1, 100);
	out->webp_quality = config_get_int_clamp(cfg, "webp.quality", 85, 0, 100);
	out->webp_lossless = config_get_bool(cfg, "webp.lossless", false);
	out->hdr = config_get_bool(cfg, "capture.hdr", false);
	return 0;
}
