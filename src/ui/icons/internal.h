// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_ICONS_INTERNAL_H
#define GRABIT_UI_ICONS_INTERNAL_H

#include <stddef.h>
#include <string.h>
#include <strings.h>

#define MAX_THEMES 12
#define MAX_BASES 12
#define PATH_CAP 4096

struct ui_icon_scan {
	char themes[MAX_THEMES][128];
	size_t n_themes;
	char bases[MAX_BASES][PATH_CAP];
	size_t n_bases;
	char pixmaps[MAX_BASES][PATH_CAP];
	size_t n_pixmaps;
};

enum icon_kind { ICON_NONE,
				 ICON_PNG,
				 ICON_SVG };

static inline enum icon_kind icon_kind(const char *name) {
	const char *dot = name ? strrchr(name, '.') : NULL;
	if (!dot) return ICON_NONE;
	if (strcasecmp(dot, ".svg") == 0) return ICON_SVG;
	if (strcasecmp(dot, ".png") == 0) return ICON_PNG;
	return ICON_NONE;
}

#endif
