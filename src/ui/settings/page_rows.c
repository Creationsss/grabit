// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/internal.h"

#include "region/keys/keybinds.h"
#include "region/region.h"
#include "ui/settings/hist.h"
#include "ui/settings/jobs.h"
#include "ui/settings/uploaders.h"
#include "util/paths.h"
#include "util/util.h"

#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

bool set_override_file(struct settings_state *st, const struct set_row *r, char *out, size_t n) {
	const char *path = r->no_config ? NULL : config_source(&st->cfg, r->key);
	if (!path || !out) return path != NULL;
	const char *dir = paths_config_dir();
	size_t dl = dir ? strlen(dir) : 0;
	if (dl && strncmp(path, dir, dl) == 0 && path[dl] == '/')
		snprintf(out, n, "%s", path + dl + 1);
	else
		grabit_tilde_path(path, out, n);
	return true;
}

static void open_config(struct settings_state *st, struct set_row *r) {
	(void)r;
	const char *path = paths_config_file();
	char shown[PATH_MAX];
	grabit_tilde_path(paths_config_file(), shown, sizeof shown);
	if (!path || paths_mkdir_p(paths_config_dir(), 0755) != 0) {
		set_toast(st, "Could not find the config folder");
		return;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0) close(fd);
	int rc = grabit_xdg_open(path);
	if (rc == -2)
		set_toast(st, "xdg-open is not installed; the config is at %s", shown);
	else if (rc < 0)
		set_toast(st, "Could not start xdg-open");
	else
		set_toast(st, "Opened %s", shown);
}

static int add_config_row(struct settings_state *st, struct set_page *p) {
	char shown[PATH_MAX];
	grabit_tilde_path(paths_config_file(), shown, sizeof shown);
	char *key = strdup(shown);
	if (!key) return -1;
	struct set_row *r = set_extra_row(st, p, key, "Config file",
									  "opens in your default editor; saved edits show up here");
	if (!r) return -1;
	r->owned_key = key;
	r->button = "Open";
	r->action = open_config;
	return 0;
}

int set_add_general_rows(struct settings_state *st, struct set_page *p) {
	size_t first = p->n;
	for (size_t i = 0; i < p->n; i++)
		if (strncmp(p->rows[i]->key, "history.", 8) == 0 && first == p->n) first = i;
	if (add_config_row(st, p) != 0) return -1;
	struct set_row *config = p->rows[p->n - 1];
	memmove(&p->rows[first + 1], &p->rows[first], (p->n - 1 - first) * sizeof *p->rows);
	p->rows[first++] = config;
	if (set_add_history_clear_rows(st, p) != 0) return -1;
	for (size_t i = first; i < p->n; i++)
		if (strncmp(p->rows[i]->key, "history.", 8) == 0 || strncmp(p->rows[i]->key, "grabit history", 14) == 0)
			p->rows[i]->section = "History";
	return 0;
}

int set_add_uploads_rows(struct settings_state *st, struct set_page *p) {
	struct set_row *t = set_extra_row(st, p, "grabit upload test", "Test upload",
									  "uploads a small test image to the upload service, then deletes it again where the service allows it");
	if (!t) return -1;
	t->button = "Test";
	t->action = set_test_upload;
	struct set_row *r = set_extra_row(st, p, "grabit sxcu add", "Add uploader",
									  "path to a ShareX .sxcu file; it is copied into grabit's uploaders and can then be picked as the upload service");
	if (!r) return -1;
	r->submit = set_add_sxcu;
	r->info.example = "~/Downloads/uploader.sxcu";
	return 0;
}

int set_add_update_row(struct settings_state *st, struct set_page *p) {
	struct set_row *in = set_extra_row(st, p, "grabit plugin add", "Install plugin",
									   "a git URL, an ssh address such as git@host:user/repo, or a local "
									   "folder with the plugin's repo (or drop the folder on this window); "
									   "grabit clones and builds it, which can take a while");
	if (!in) return -1;
	in->submit = set_install_plugin;
	in->info.example = "https://github.com/<user>/<plugin>";
	struct set_row *r = set_extra_row(st, p, "grabit plugin update", "Update plugins",
									  "pulls and rebuilds each plugin, or fetches its new release; this can take a while");
	if (!r) return -1;
	r->button = SET_UPDATE_ALL;
	r->action = set_update_plugins;
	return 0;
}

struct set_row *set_submit_row(struct settings_state *st,
							   bool (*fn)(struct settings_state *st, const char *value)) {
	for (size_t i = 0; i < st->all.n; i++)
		if (st->all.rows[i]->submit == fn) return st->all.rows[i];
	return NULL;
}

struct action_def {
	enum region_action act;
	const char *label;
	const char *section;
};

static const struct action_def ACTIONS[] = {
	{KA_CONFIRM, "Confirm", "General"},
	{KA_CANCEL, "Cancel", "General"},
	{KA_MAGNIFIER, "Magnifier", "General"},
	{KA_POP_OUT, "Edit in a window", "General"},
	{KA_TEXT_SELECT, "Select text", "Selection"},
	{KA_SELECT_ALL, "Select all", "Selection"},
	{KA_REGION_MODE, "Select region", "Selection"},
	{KA_EDIT_MODE, "Move/resize annotations", "Selection"},
	{KA_UNDO, "Undo", "History"},
	{KA_REDO, "Redo", "History"},
	{KA_DELETE, "Delete", "History"},
	{KA_NUDGE_LEFT, "Nudge left", "Nudge"},
	{KA_NUDGE_RIGHT, "Nudge right", "Nudge"},
	{KA_NUDGE_UP, "Nudge up", "Nudge"},
	{KA_NUDGE_DOWN, "Nudge down", "Nudge"},
	{KA_ZOOM_IN, "Zoom in", "Window"},
	{KA_ZOOM_OUT, "Zoom out", "Window"},
	{KA_ZOOM_FIT, "Fit to window", "Window"},
	{KA_ZOOM_ACTUAL, "Actual size", "Window"},
};

static int push_bind(struct settings_state *st, struct set_page *p, const char *key,
					 const char *label, const char *section) {
	if (!key) return 0;
	struct set_row *r = set_new_row(st, key, label, NULL);
	if (!r) return 0;
	r->section = section;
	return set_page_push(p, r);
}

int set_build_keybinds(struct settings_state *st, struct set_page *p) {
	p->title = "Keybinds";
	p->note = "comma-separated, e.g. \"Enter, Ctrl+s\" or \"mouse:right\"; the record button captures them live";
	bool done[KA_COUNT] = {0};
	for (size_t i = 0; i < sizeof ACTIONS / sizeof *ACTIONS; i++) {
		done[ACTIONS[i].act] = true;
		if (push_bind(st, p, region_keybind_action_key(ACTIONS[i].act), ACTIONS[i].label,
					  ACTIONS[i].section) != 0)
			return -1;
	}
	for (int a = 0; a < KA_COUNT; a++)
		if (!done[a] && push_bind(st, p, region_keybind_action_key(a), NULL, "General") != 0)
			return -1;
	for (int t = 0; t < TOOL_COUNT; t++) {
		const char *key = region_keybind_tool_key(t);
		if (!region_keybind_default(key)) continue;
		const char *section = region_tool_group_label(t);
		if (push_bind(st, p, key, region_tool_label(t), section ? section : "Other tools") != 0)
			return -1;
	}
	return 0;
}
