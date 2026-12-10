// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings_internal.h"

#include "clipboard/clipboard.h"
#include "ui/settings_events.h"
#include "ui/settings_hist.h"
#include "ui/settings_jobs.h"
#include "upload/sxcu.h"
#include "upload/upload.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONFIRM_KEY "history.confirm_delete"

static void act_copy_link(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (e) set_copy_text(st, e->url, "link");
}

static void act_open_link(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (e) set_open_target(st, e->url);
}

static void act_copy_image(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (e)
		set_toast(st, "%s",
				  clipboard_set_image_file(e->path) == 0 ? "Copied the image" : "Could not copy the image");
}

static void act_open_file(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (e) set_open_target(st, e->path);
}

static void act_show_folder(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (!e || !e->path) return;
	char dir[4096];
	snprintf(dir, sizeof dir, "%s", e->path);
	char *slash = strrchr(dir, '/');
	if (slash && slash != dir) *slash = '\0';
	set_open_target(st, dir);
}

static void act_copy_path(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (e) set_copy_text(st, e->path, "path");
}

static void add_target(struct settings_state *st, size_t *n, const char *service) {
	if (!service || !service[0] || *n == SET_MAX_ACTIONS) return;
	for (size_t i = 0; i < *n; i++)
		if (strcmp(st->up_labels[i], service) == 0) return;
	const char *missing = NULL;
	if (upload_test_check(&st->cfg, service, &missing) != UPLOAD_TEST_READY) return;
	snprintf(st->up_labels[(*n)++], sizeof st->up_labels[0], "%s", service);
}

static size_t upload_targets(struct settings_state *st) {
	size_t n = 0;
	add_target(st, &n, config_get(&st->cfg, "service"));
	struct set_row *svc = set_find_row(st, "service");
	for (size_t i = 0; svc && svc->info.values && svc->info.values[i]; i++)
		add_target(st, &n, svc->info.values[i]);
	char **names = NULL;
	size_t count = 0;
	if (sxcu_dir_list(&names, &count) == 0) {
		for (size_t i = 0; i < count; i++)
			add_target(st, &n, names[i]);
		grabit_strv_free(names, count);
	}
	return n;
}

static bool spawn_job(struct settings_state *st, pid_t *slot, const char *what,
					  const char *const *args) {
	if (*slot > 0) {
		set_toast(st, "Wait for the current %s to finish", what);
		return false;
	}
	pid_t pid = set_spawn_self(st, NULL, args);
	if (pid == -1) set_toast(st, "Could not start the %s", what);
	if (pid < 0) return false;
	*slot = pid;
	return true;
}

static void upload_to(struct settings_state *st, const char *service) {
	const struct history_entry *e = st->up_id ? set_hist_find(st, st->up_id) : NULL;
	if (!e || !history_has_file(e)) {
		set_toast(st, "This file is gone");
		return;
	}
	char flag[80];
	snprintf(flag, sizeof flag, "--%s", service);
	if (!spawn_job(st, &st->up_pid, "upload", (const char *const[]){"-f", e->path, flag, NULL}))
		return;
	snprintf(st->up_job_name, sizeof st->up_job_name, "%s", grabit_basename(e->path));
	snprintf(st->up_service, sizeof st->up_service, "%s", service);
	set_toast(st, "Uploading %s to %s", st->up_job_name, service);
}

static void act_upload(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (!e || !history_has_file(e)) return;
	size_t n = upload_targets(st);
	if (n == 0) {
		set_toast(st, "Set up an upload service on the Uploads page first");
		return;
	}
	size_t row = st->popup_row;
	double bx = st->popup_x, by = st->popup_y;
	if (set_hist_view_shown(st) && !set_hist_view_anchor(st, n, &row, &bx, &by)) return;
	free(st->up_id);
	st->up_id = strdup(id);
	if (!st->up_id) return;
	set_open_actions(st, row, bx, by, NULL);
	for (size_t i = 0; i < n; i++)
		set_add_action(st, st->up_labels[i], upload_to);
	if (st->focus_visible) st->popup_hover = 0;
}

static void delete_now(struct settings_state *st, const char *id) {
	if (!spawn_job(st, &st->hist_pid, "delete",
				   (const char *const[]){"history", "delete", id, "--yes", NULL}))
		return;
	const struct history_entry *e = set_hist_find(st, id);
	snprintf(st->hist_job_name, sizeof st->hist_job_name, "%s", e ? set_hist_name(e) : "the entry");
	set_toast(st, "Deleting %s", st->hist_job_name);
}

static void act_delete(struct settings_state *st, const char *id) {
	const struct history_entry *e = set_hist_find(st, id);
	if (!e) return;
	if (!history_can_delete_host(e) && !history_can_delete_file(e)) {
		set_hist_forget(st, e->id);
		return;
	}
	char what[200], title[96], text[256];
	history_delete_summary(e, HISTORY_DELETE_BOTH, what, sizeof what);
	what[0] = (char)(what[0] == 'd' ? 'D' : what[0]);
	snprintf(title, sizeof title, "Delete %s?", set_hist_name(e));
	snprintf(text, sizeof text, "%s.%s", what,
			 history_host_keeps(e) ? " The host has no delete, so the link stays up." : "");
	set_confirm(st, CONFIRM_KEY, title, text, "Delete", delete_now, e->id);
}

size_t set_hist_actions(const struct history_entry *e, struct set_hist_action *out) {
	size_t n = 0;
	bool file = history_has_file(e);
	if (e->kind == HISTORY_UPLOAD) {
		out[n++] = (struct set_hist_action){"Copy link", act_copy_link};
		out[n++] = (struct set_hist_action){"Open link", act_open_link};
	}
	if (file && !e->video) out[n++] = (struct set_hist_action){"Copy image", act_copy_image};
	if (file) {
		out[n++] = (struct set_hist_action){e->kind == HISTORY_UPLOAD ? "Open file" : "Open",
											act_open_file};
		out[n++] = (struct set_hist_action){"Show in folder", act_show_folder};
		out[n++] = (struct set_hist_action){"Upload to\xe2\x80\xa6", act_upload};
	}
	if (e->path && e->kind == HISTORY_FILE)
		out[n++] = (struct set_hist_action){"Copy path", act_copy_path};
	if (history_can_delete_file(e) || history_can_delete_host(e))
		out[n++] = (struct set_hist_action){"Delete\xe2\x80\xa6", act_delete};
	out[n++] = (struct set_hist_action){"Forget", set_hist_forget};
	return n;
}

void set_hist_open_menu(struct settings_state *st, size_t row, const struct history_entry *e,
						double bx, double by) {
	char *arg = strdup(e->id);
	if (!arg) return;
	set_open_actions(st, row, bx, by, arg);
	struct set_hist_action acts[SET_MAX_ACTIONS];
	size_t n = set_hist_actions(e, acts);
	for (size_t i = 0; i < n; i++)
		set_add_action(st, acts[i].label, acts[i].fn);
}
