// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "args.h"

#include "log.h"
#include "upload/upload.h"
#include "util/util.h"

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool is_silent_flag(const char *a) {
	return strcmp(a, "--silent") == 0 || strcmp(a, "--quiet") == 0 ||
		   strcmp(a, "-q") == 0;
}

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

static bool is_debug_flag(const char *a) {
	return strcmp(a, "-d") == 0 || strcmp(a, "--debug") == 0;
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

void args_pre_scan(int argc, char **argv, bool *silent, bool *debug) {
	for (int i = 1; i < argc; i++) {
		if (is_silent_flag(argv[i]))
			*silent = true;
		else if (is_debug_flag(argv[i]))
			*debug = true;
		else if (strcmp(argv[i], "--no-color") == 0 ||
				 strcmp(argv[i], "--no-colour") == 0)
			log_color_disable();
	}
}

static int parse_delay(const char *v, int *out) {
	char *end = NULL;
	long n = v && *v ? strtol(v, &end, 10) : 0;
	if (!v || !*v || !end || *end != '\0' || n < 0 || n > 3600) {
		log_error("--delay requires a whole number of seconds (0-3600)");
		return -1;
	}
	*out = (int)n;
	return 0;
}

static int set_action(struct args *a, enum action act, const char *flag) {
	if (a->action == act) return 0;
	if (a->action != ACTION_NONE) {
		log_error("conflicting actions: %s contradicts an earlier flag", flag);
		return -1;
	}
	a->action = act;
	return 0;
}

int args_parse(int argc, char **argv, struct args *out) {
	memset(out, 0, sizeof *out);

	bool positional_only = false;
	for (int i = 1; i < argc; i++) {
		const char *arg = argv[i];

		if (!positional_only && strcmp(arg, "--") == 0) {
			positional_only = true;
			continue;
		}
		if (positional_only) {
			if (out->file) {
				log_error("unexpected extra argument: %s", arg);
				return -1;
			}
			out->file = arg;
			continue;
		}

		if (strcmp(arg, "-c") == 0 || strcmp(arg, "--copy") == 0) {
			if (set_action(out, ACTION_COPY, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "-u") == 0 || strcmp(arg, "--upload") == 0) {
			if (set_action(out, ACTION_UPLOAD, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "-o") == 0 ||
			strcmp(arg, "--output") == 0 ||
			strcmp(arg, "--save") == 0) {
			if (set_action(out, ACTION_OUTPUT, arg) != 0) return -1;
			if (i + 1 < argc && argv[i + 1][0] != '-') out->out_path = argv[++i];
			continue;
		}
		const char *out_eq = NULL;
		if (strncmp(arg, "--output=", 9) == 0)
			out_eq = arg + 9;
		else if (strncmp(arg, "--save=", 7) == 0)
			out_eq = arg + 7;
		else if (strncmp(arg, "-o=", 3) == 0)
			out_eq = arg + 3;
		if (out_eq) {
			if (set_action(out, ACTION_OUTPUT, "--output") != 0) return -1;
			if (!*out_eq) {
				log_error("--output= requires a path");
				return -1;
			}
			out->out_path = out_eq;
			continue;
		}
		if (strcmp(arg, "--tesseract") == 0) {
			if (set_action(out, ACTION_OCR, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--record") == 0) {
			if (set_action(out, ACTION_RECORD, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--pin") == 0) {
			if (set_action(out, ACTION_PIN, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--grab") == 0) {
			if (set_action(out, ACTION_PIN_GRAB, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--release") == 0) {
			if (set_action(out, ACTION_PIN_RELEASE, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--close-all") == 0) {
			if (set_action(out, ACTION_PIN_CLOSE_ALL, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--pause") == 0) {
			if (set_action(out, ACTION_REC_PAUSE, arg) != 0) return -1;
			continue;
		}
		if (strcmp(arg, "--tray") == 0) {
			if (set_action(out, ACTION_TRAY, arg) != 0) return -1;
			continue;
		}

		if (strcmp(arg, "-e") == 0 ||
			strcmp(arg, "--edit") == 0) {
			out->edit = true;
			continue;
		}
		if (strcmp(arg, "--edit-window") == 0) {
			out->edit = true;
			out->edit_window = true;
			continue;
		}
		if (strcmp(arg, "--edit-overlay") == 0) {
			out->edit = true;
			out->edit_overlay = true;
			continue;
		}
		if (strcmp(arg, "--cursor") == 0) {
			out->cursor = true;
			continue;
		}
		if (strcmp(arg, "-L") == 0 || strcmp(arg, "--last") == 0) {
			out->last_region = true;
			continue;
		}
		if (strcmp(arg, "--no-last") == 0) {
			out->no_last = true;
			continue;
		}
		if (strcmp(arg, "--delay") == 0) {
			if (++i >= argc) {
				log_error("--delay requires a number of seconds");
				return -1;
			}
			if (parse_delay(argv[i], &out->delay_secs) != 0) return -1;
			out->delay_set = true;
			continue;
		}
		if (strncmp(arg, "--delay=", 8) == 0) {
			if (parse_delay(arg + 8, &out->delay_secs) != 0) return -1;
			out->delay_set = true;
			continue;
		}
		if (strcmp(arg, "--chunked") == 0) {
			out->chunked = true;
			continue;
		}
		if (strcmp(arg, "-w") == 0 || strcmp(arg, "--window") == 0) {
			out->window = true;
			continue;
		}
		if (strcmp(arg, "-F") == 0 || strcmp(arg, "--fullscreen") == 0) {
			out->fullscreen = true;
			continue;
		}
		if (strncmp(arg, "--fullscreen=", 13) == 0) {
			out->fullscreen = true;
			out->fullscreen_target = arg + 13;
			if (!*out->fullscreen_target) {
				log_error("--fullscreen=<monitor> requires a number or name");
				return -1;
			}
			continue;
		}
		if (strcmp(arg, "--no-tray") == 0) {
			out->no_tray = true;
			continue;
		}
		if (strcmp(arg, "--no-upload") == 0) {
			out->no_upload = true;
			continue;
		}
		if (strcmp(arg, "--no-color") == 0 || strcmp(arg, "--no-colour") == 0) {
			continue;
		}
		if (is_silent_flag(arg)) {
			out->silent = true;
			continue;
		}
		if (is_debug_flag(arg)) {
			continue;
		}

		if (strcmp(arg, "-f") == 0 || strcmp(arg, "--file") == 0) {
			if (++i >= argc) {
				log_error("-f/--file requires a file argument");
				return -1;
			}
			out->file = argv[i];
			continue;
		}

		if (strcmp(arg, "--filename") == 0) {
			if (++i >= argc || !argv[i][0]) {
				log_error("--filename requires a non-empty template");
				return -1;
			}
			out->filename_tpl = argv[i];
			continue;
		}
		if (strncmp(arg, "--filename=", 11) == 0) {
			out->filename_tpl = arg + 11;
			if (!*out->filename_tpl) {
				log_error("--filename requires a non-empty template");
				return -1;
			}
			continue;
		}

		if (strcmp(arg, "--translate") == 0) {
			out->translate = true;
			continue;
		}
		if (strcmp(arg, "--show") == 0) {
			out->show = true;
			continue;
		}
		if (strcmp(arg, "--no-copy") == 0) {
			out->no_copy = true;
			continue;
		}
		if (strncmp(arg, "--translate=", 12) == 0) {
			out->translate = true;
			out->translate_to = arg + 12;
			if (!*out->translate_to) {
				log_error("--translate=<lang> requires a non-empty target");
				return -1;
			}
			continue;
		}

		if (strcmp(arg, "--format") == 0) {
			if (++i >= argc) {
				log_error("--format requires a value (png|jpeg|webp)");
				return -1;
			}
			if (!argv[i][0]) {
				log_error("--format requires a non-empty value (png|jpeg|webp)");
				return -1;
			}
			out->format = argv[i];
			continue;
		}
		if (strncmp(arg, "--format=", 9) == 0) {
			out->format = arg + 9;
			if (!*out->format) {
				log_error("--format requires a non-empty value (png|jpeg|webp)");
				return -1;
			}
			continue;
		}

		if (arg[0] == '-' && arg[1] == '-' && arg[2] != '\0') {
			const char *name = arg + 2;
			if (upload_service_known(name)) {
				if (out->service && strcmp(out->service, name) != 0) {
					log_error("conflicting services: %s vs %s", out->service, name);
					return -1;
				}
				out->service = name;
				continue;
			}
			char suggest[64];
			if (upload_suggest_service(name, suggest, sizeof suggest) == 0) {
				log_error("unknown flag `--%s` (did you mean `--%s`?)", name, suggest);
				return -1;
			}
		}

		log_error("unknown argument: %s (try `grabit --help`)", arg);
		return -1;
	}

	if (out->file && access(out->file, R_OK) != 0) {
		log_error("cannot read %s: %s", out->file, strerror(errno));
		return -1;
	}

	if (out->service && out->action == ACTION_NONE) out->action = ACTION_UPLOAD;
	if (out->service && out->action != ACTION_UPLOAD &&
		out->action != ACTION_RECORD) {
		log_error("--%s only makes sense with -u or --record", out->service);
		return -1;
	}

	bool recording = out->action == ACTION_RECORD;
	const struct {
		bool a, b;
		const char *na, *nb;
	} CLASH[] = {
		{recording, out->file, "--record", "-f"},
		{out->fullscreen, out->file, "--fullscreen", "-f"},
		{out->window, out->file, "--window", "-f"},
		{out->window, out->fullscreen, "--window", "--fullscreen"},
		{out->window, recording, "--window", "--record"},
		{out->edit_window, out->edit_overlay, "--edit-window", "--edit-overlay"},
	};
	for (size_t i = 0; i < sizeof CLASH / sizeof CLASH[0]; i++) {
		if (!CLASH[i].a || !CLASH[i].b) continue;
		log_error("%s cannot be combined with %s", CLASH[i].na, CLASH[i].nb);
		return -1;
	}

	if (out->edit) {
		bool edit_applies = out->action == ACTION_UPLOAD ||
							out->action == ACTION_COPY ||
							out->action == ACTION_OUTPUT ||
							out->action == ACTION_PIN ||
							out->action == ACTION_OCR ||
							out->action == ACTION_NONE;
		if (!edit_applies) log_warn("--edit is ignored for this action");
	}
	if (out->no_tray && out->action != ACTION_RECORD && out->action != ACTION_NONE) {
		log_warn("--no-tray only applies to --record");
	}
	if (out->file && out->format) {
		log_warn("--format is ignored when -f is used");
	}
	if (out->file && out->filename_tpl) {
		log_warn("--filename is ignored when -f is used");
	}
	if (out->translate && out->action != ACTION_OCR) {
		log_warn("--translate only applies to --tesseract");
		out->translate = false;
	}
	if (out->show && out->action != ACTION_OCR) {
		log_warn("--show only applies to --tesseract");
		out->show = false;
	}
	if (out->no_copy && out->action != ACTION_OCR) {
		log_warn("--no-copy only applies to --tesseract");
		out->no_copy = false;
	}
	if (out->no_upload && out->action != ACTION_RECORD) {
		log_warn("--no-upload only applies to --record");
		out->no_upload = false;
	}
	if (out->chunked && out->service && strcmp(out->service, "zipline") != 0) {
		log_warn("--chunked only applies to zipline uploads");
		out->chunked = false;
	}
	if (out->cursor && out->action == ACTION_RECORD) {
		log_warn("--cursor is ignored for --record; set recording.cursor instead");
		out->cursor = false;
	}
	if (out->format && out->action == ACTION_RECORD) {
		log_warn("--format is ignored for --record; set recording.format instead");
		out->format = NULL;
	}
	if (out->last_region && out->no_last) {
		log_error("--last cannot be combined with --no-last");
		return -1;
	}
	if (out->last_region && out->fullscreen) {
		log_warn("--last is ignored with --fullscreen");
		out->last_region = false;
	}

	return 0;
}
