// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "app/args.h"
#include "config/config.h"
#include "history/history.h"
#include "notify/notify.h"
#include "plugin/dispatch.h"
#include "plugin/plugin.h"
#include "ui/ui.h"
#include "upload/upload.h"
#include "util/log.h"

#include "app/app.h"

static bool is_value_flag(const char *s) {
	return strcmp(s, "-f") == 0 || strcmp(s, "--filename") == 0 ||
		   strcmp(s, "--format") == 0 || strcmp(s, "--delay") == 0;
}

static bool plugin_argv_has_input(int argc, char **argv) {
	for (int i = 1; i < argc; i++) {
		if (argv[i][0] == '-') {
			if (is_value_flag(argv[i])) i++;
			continue;
		}
		return true;
	}
	return false;
}

char *gapp_plugin_capture(const char *name, int argc, char **argv) {
	bool force_capture = false;
	bool no_capture = false;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--capture") == 0)
			force_capture = true;
		else if (strcmp(argv[i], "--no-capture") == 0)
			no_capture = true;
	}

	bool manifest_auto = false;
	struct plugin_manifest m;
	if (plugin_manifest_load(name, &m) == 0) {
		manifest_auto = m.capture_auto;
		plugin_manifest_free(&m);
	}

	if (no_capture ||
		(!force_capture && !(manifest_auto && !plugin_argv_has_input(argc, argv))))
		return NULL;

	struct config cap_cfg;
	if (config_load_full(&cap_cfg) != 0) {
		log_error("plugin: --capture: config_load failed");
		exit(1);
	}
	notify_init(&cap_cfg, log_is_silent());
	struct args ca = {0};
	bool cap_is_temp = false;
	char *captured =
		gapp_capture_to_file(&ca, &cap_cfg, ACTION_OUTPUT, &cap_is_temp, NULL, NULL);
	config_free(&cap_cfg);
	if (!captured) exit(1);
	log_debug("plugin: captured %s for %s", captured, name);
	return captured;
}

static const struct {
	const char *name;
	gapp_command_fn run;
} COMMANDS[] = {
	{"settings", cmd_settings},
	{"set", cmd_set},
	{"get", cmd_get},
	{"unset", cmd_unset},
	{"sxcu", cmd_sxcu},
	{"upload", cmd_upload},
	{"history", cmd_history},
	{"plugin", cmd_plugin},
};
#define N_COMMANDS (sizeof COMMANDS / sizeof *COMMANDS)

void gapp_print_command_names(void) {
	for (size_t i = 0; i < N_COMMANDS; i++)
		printf("%s%s", i ? "|" : "", COMMANDS[i].name);
}

gapp_command_fn gapp_find_command(const char *name) {
	for (size_t i = 0; i < N_COMMANDS; i++)
		if (strcmp(COMMANDS[i].name, name) == 0) return COMMANDS[i].run;
	return NULL;
}

bool gapp_name_is_reserved(const char *name) {
	return name && (strcmp(name, "help") == 0 || gapp_find_command(name));
}

int gapp_try_dispatch_plugin(const char *name, int argc, char **argv) {
	if (!plugin_name_is_valid(name)) return -1;
	char path[1024];
	int found = plugin_resolve(name, path, sizeof path);
	if (found == -2) plugin_log_disabled(name);
	if (found != 0) return found == -2 ? 1 : -1;

	char *captured;
	char **new_argv = plugin_dispatch_argv(name, path, argc, argv, false, &captured);
	if (!new_argv) return -1;
	execv(path, new_argv);
	int err = errno;
	free(new_argv);
	free(captured);
	log_error("plugin: exec %s: %s", path, strerror(err));
	return 1;
}
