// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "app/args.h"

#include "util/log.h"
#include "util/util.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

static const char *const RESERVED_FLAGS[] = {
	"chunked",
	"close-all",
	"copy",
	"cursor",
	"debug",
	"delay",
	"edit",
	"edit-overlay",
	"edit-window",
	"file",
	"filename",
	"format",
	"fullscreen",
	"grab",
	"help",
	"last",
	"no-color",
	"no-colour",
	"no-copy",
	"no-last",
	"no-tray",
	"no-upload",
	"output",
	"pause",
	"pin",
	"quiet",
	"record",
	"release",
	"save",
	"show",
	"silent",
	"tesseract",
	"translate",
	"tray",
	"upload",
	"version",
	"window",
	NULL,
};

bool args_flag_name_taken(const char *name) {
	if (!name) return false;
	for (size_t i = 0; RESERVED_FLAGS[i]; i++)
		if (strcmp(name, RESERVED_FLAGS[i]) == 0) return true;
	return false;
}

bool args_is_help_flag(const char *a) {
	return strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0;
}

bool args_wants_help(int argc, char **argv) {
	for (int i = 0; i < argc; i++)
		if (args_is_help_flag(argv[i])) return true;
	return false;
}

bool args_is_version_flag(const char *a) {
	return strcmp(a, "--version") == 0 || strcmp(a, "-V") == 0;
}

const char *const grabit_action_names[] = {"upload", "copy", "save", "pin", NULL};

static const enum action ACTION_FOR_NAME[] = {ACTION_UPLOAD, ACTION_COPY, ACTION_OUTPUT,
											  ACTION_PIN};

_Static_assert(sizeof grabit_action_names / sizeof *grabit_action_names ==
				   sizeof ACTION_FOR_NAME / sizeof *ACTION_FOR_NAME + 1,
			   "grabit_action_names and ACTION_FOR_NAME must stay parallel");

enum action args_default_action(const char *name) {
	if (!name || !name[0]) return ACTION_COPY;
	for (size_t i = 0; grabit_action_names[i]; i++) {
		if (strcmp(name, grabit_action_names[i]) == 0) return ACTION_FOR_NAME[i];
	}
	log_warn("default_action `%s` is not one of %s; copying", name,
			 grabit_join_names(grabit_action_names));
	return ACTION_COPY;
}
