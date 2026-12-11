// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "config/internal.h"
#include "region/keys/keybinds.h"

#include <ctype.h>
#include <stdbool.h>
#include <string.h>

static const char *BOOL_KEYS[] = {"notifications", "log.enabled", "save_captures", "also_save",
								  "save_state", "webp.lossless", "recording.cursor",
								  "recording.tray", "recording.show_dimensions",
								  "sound.enabled", "capture.cursor", "capture.hdr",
								  "region.window_snap", "region.window_borders",
								  "region.snap_animation", "region.confirm",
								  "region.show_coords", "region.magnifier_edits",
								  "region.repeat_last", "services.zipline.chunked",
								  "edit.always", "edit.instant_capture", "edit.smooth",
								  "edit.eyedropper_edits", "edit.start_with_tool",
								  "preview.enabled", "plugins.confirm_remove",
								  "history.enabled", "history.ocr", "history.confirm_delete",
								  NULL};

static const char *STATE_KEYS[] = {"edit.color", "edit.width", "edit.tool", "edit.toolbar_pos",
								   "edit.swatches", "region.last", "gui.settings_size",
								   "gui.settings_page", NULL};

static const char *const INTERNAL_KEYS[] = {"region.last", "edit.toolbar_pos",
											"gui.settings_size", "gui.settings_page", NULL};

static const char *const KNOWN_SERVICES[] = {"zipline", "nest", "fakecrime", "ez", "guns", "pixelvault", NULL};

const char *const *cfg_builtin_services(void) {
	return KNOWN_SERVICES;
}

static bool contains_ci(const char *hay, const char *needle) {
	size_t nl = strlen(needle);
	for (const char *p = hay; *p; p++) {
		size_t i = 0;
		while (i < nl && p[i] && tolower((unsigned char)p[i]) == needle[i])
			i++;
		if (i == nl) return true;
	}
	return false;
}

bool cfg_key_is_secret(const char *key) {
	static const char *const NEEDLES[] = {"auth", "secret", "token",
										  "key", "password", "passwd",
										  "session", "cookie", "bearer", NULL};
	if (!key) return false;
	const char *dot = strrchr(key, '.');
	const char *leaf = dot ? dot + 1 : key;
	for (size_t i = 0; NEEDLES[i]; i++)
		if (contains_ci(leaf, NEEDLES[i])) return true;
	return false;
}

bool cfg_in_list(const char *needle, const char *const *list) {
	for (size_t i = 0; list[i]; i++) {
		if (strcmp(list[i], needle) == 0) return true;
	}
	return false;
}

bool cfg_is_bool_key(const char *key) {
	return cfg_in_list(key, BOOL_KEYS);
}

bool cfg_is_internal_key(const char *key) {
	return cfg_in_list(key, INTERNAL_KEYS);
}

bool cfg_is_state_key(const char *key) {
	return cfg_in_list(key, STATE_KEYS);
}

bool cfg_key_is_known(const char *key) {
	return strcmp(key, "save_captures") == 0 || cfg_help_key_listed(key) ||
		   (strncmp(key, "services.zipline.headers.", 25) == 0 && key[25] != '\0') ||
		   region_keybind_default(key) != NULL;
}
