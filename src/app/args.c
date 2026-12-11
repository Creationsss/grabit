// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "app/args.h"

#include "upload/upload.h"
#include "util/log.h"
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

static bool is_debug_flag(const char *a) {
	return strcmp(a, "-d") == 0 || strcmp(a, "--debug") == 0;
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

static bool flag_is(const char *arg, const char *s, const char *l) {
	return (s && strcmp(arg, s) == 0) || strcmp(arg, l) == 0;
}

static const struct {
	const char *s, *l;
	enum action act;
} ACTION_FLAGS[] = {
	{"-c", "--copy", ACTION_COPY},
	{"-u", "--upload", ACTION_UPLOAD},
	{NULL, "--tesseract", ACTION_OCR},
	{NULL, "--record", ACTION_RECORD},
	{NULL, "--pin", ACTION_PIN},
	{NULL, "--grab", ACTION_PIN_GRAB},
	{NULL, "--release", ACTION_PIN_RELEASE},
	{NULL, "--close-all", ACTION_PIN_CLOSE_ALL},
	{NULL, "--pause", ACTION_REC_PAUSE},
	{NULL, "--tray", ACTION_TRAY},
};

static int parse_flag(int argc, char **argv, int *i, struct args *out) {
	const char *arg = argv[*i];

	for (size_t k = 0; k < sizeof ACTION_FLAGS / sizeof ACTION_FLAGS[0]; k++)
		if (flag_is(arg, ACTION_FLAGS[k].s, ACTION_FLAGS[k].l))
			return set_action(out, ACTION_FLAGS[k].act, arg);

	if (strcmp(arg, "-o") == 0 || strcmp(arg, "--output") == 0 || strcmp(arg, "--save") == 0) {
		if (set_action(out, ACTION_OUTPUT, arg) != 0) return -1;
		if (*i + 1 < argc && argv[*i + 1][0] != '-') out->out_path = argv[++*i];
		return 0;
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
		return 0;
	}

	const struct {
		const char *s, *l;
		bool *a, *b;
	} BOOLS[] = {
		{"-e", "--edit", &out->edit, NULL},
		{NULL, "--edit-window", &out->edit, &out->edit_window},
		{NULL, "--edit-overlay", &out->edit, &out->edit_overlay},
		{NULL, "--cursor", &out->cursor, NULL},
		{"-L", "--last", &out->last_region, NULL},
		{NULL, "--no-last", &out->no_last, NULL},
		{NULL, "--chunked", &out->chunked, NULL},
		{"-w", "--window", &out->window, NULL},
		{"-F", "--fullscreen", &out->fullscreen, NULL},
		{NULL, "--no-tray", &out->no_tray, NULL},
		{NULL, "--no-upload", &out->no_upload, NULL},
		{NULL, "--translate", &out->translate, NULL},
		{NULL, "--show", &out->show, NULL},
		{NULL, "--no-copy", &out->no_copy, NULL},
	};
	for (size_t k = 0; k < sizeof BOOLS / sizeof BOOLS[0]; k++) {
		if (!flag_is(arg, BOOLS[k].s, BOOLS[k].l)) continue;
		*BOOLS[k].a = true;
		if (BOOLS[k].b) *BOOLS[k].b = true;
		return 0;
	}
	if (is_silent_flag(arg)) {
		out->silent = true;
		return 0;
	}
	if (is_debug_flag(arg) || flag_is(arg, "--no-color", "--no-colour")) return 0;

	if (strcmp(arg, "--delay") == 0) {
		if (++*i >= argc) {
			log_error("--delay requires a number of seconds");
			return -1;
		}
		out->delay_set = true;
		return parse_delay(argv[*i], &out->delay_secs);
	}
	if (strncmp(arg, "--delay=", 8) == 0) {
		out->delay_set = true;
		return parse_delay(arg + 8, &out->delay_secs);
	}
	if (strncmp(arg, "--fullscreen=", 13) == 0) {
		out->fullscreen = true;
		out->fullscreen_target = arg + 13;
		if (!*out->fullscreen_target) {
			log_error("--fullscreen=<monitor> requires a number or name");
			return -1;
		}
		return 0;
	}
	if (flag_is(arg, "-f", "--file")) {
		if (++*i >= argc) {
			log_error("-f/--file requires a file argument");
			return -1;
		}
		out->file = argv[*i];
		return 0;
	}

	const char *filename = strncmp(arg, "--filename=", 11) == 0 ? arg + 11 : NULL;
	if (!filename && strcmp(arg, "--filename") == 0) filename = ++*i < argc ? argv[*i] : "";
	if (filename) {
		out->filename_tpl = filename;
		if (*filename) return 0;
		log_error("--filename requires a non-empty template");
		return -1;
	}
	if (strncmp(arg, "--translate=", 12) == 0) {
		out->translate = true;
		out->translate_to = arg + 12;
		if (!*out->translate_to) {
			log_error("--translate=<lang> requires a non-empty target");
			return -1;
		}
		return 0;
	}

	const char *format = strncmp(arg, "--format=", 9) == 0 ? arg + 9 : NULL;
	if (!format && strcmp(arg, "--format") == 0) {
		if (++*i >= argc) {
			log_error("--format requires a value (png|jpeg|webp)");
			return -1;
		}
		format = argv[*i];
	}
	if (format) {
		out->format = format;
		if (*format) return 0;
		log_error("--format requires a non-empty value (png|jpeg|webp)");
		return -1;
	}

	if (arg[0] == '-' && arg[1] == '-' && arg[2] != '\0') {
		const char *name = arg + 2;
		if (upload_service_known(name)) {
			if (out->service && strcmp(out->service, name) != 0) {
				log_error("conflicting services: %s vs %s", out->service, name);
				return -1;
			}
			out->service = name;
			return 0;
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

int args_parse(int argc, char **argv, struct args *out) {
	memset(out, 0, sizeof *out);

	bool positional_only = false;
	for (int i = 1; i < argc; i++) {
		const char *arg = argv[i];
		if (!positional_only && strcmp(arg, "--") == 0) {
			positional_only = true;
		} else if (!positional_only) {
			if (parse_flag(argc, argv, &i, out) != 0) return -1;
		} else if (out->file) {
			log_error("unexpected extra argument: %s", arg);
			return -1;
		} else {
			out->file = arg;
		}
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
	if (out->no_tray && !recording && out->action != ACTION_NONE)
		log_warn("--no-tray only applies to --record");
	if (out->file && out->format) log_warn("--format is ignored when -f is used");
	if (out->file && out->filename_tpl) log_warn("--filename is ignored when -f is used");
	bool ocr = out->action == ACTION_OCR;
	const struct {
		bool *flag;
		bool applies;
		const char *msg;
	} DROPS[] = {
		{&out->translate, ocr, "--translate only applies to --tesseract"},
		{&out->show, ocr, "--show only applies to --tesseract"},
		{&out->no_copy, ocr, "--no-copy only applies to --tesseract"},
		{&out->no_upload, recording, "--no-upload only applies to --record"},
		{&out->chunked, !out->service || strcmp(out->service, "zipline") == 0,
		 "--chunked only applies to zipline uploads"},
		{&out->cursor, !recording, "--cursor is ignored for --record; set recording.cursor instead"},
	};
	for (size_t i = 0; i < sizeof DROPS / sizeof DROPS[0]; i++) {
		if (!*DROPS[i].flag || DROPS[i].applies) continue;
		log_warn("%s", DROPS[i].msg);
		*DROPS[i].flag = false;
	}
	if (out->format && recording) {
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
