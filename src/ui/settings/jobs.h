// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_JOBS_H
#define GRABIT_UI_SETTINGS_JOBS_H

#include "ui/settings/internal.h"

#include <stdbool.h>
#include <stddef.h>

#include <sys/types.h>

#define SET_PROGRESS_FD 3
#define SET_PROGRESS_FD_STR "3"

struct set_spawn {
	const char *env;
	int out_fd;
	int prog_fd;
};

pid_t set_spawn_self(struct settings_state *st, const struct set_spawn *opt,
					 const char *const *args);
int set_reap(pid_t *pid);
void set_copy_text(struct settings_state *st, const char *text, const char *what);
void set_open_target(struct settings_state *st, const char *target);
void set_sync_list(struct settings_state *st, size_t page, const struct set_list *l,
				   char **names, size_t n);
void set_refresh_plugins(struct settings_state *st);
void set_update_plugins(struct settings_state *st, struct set_row *r);
bool set_jobs_poll(struct settings_state *st);
void set_jobs_free(struct settings_state *st);
bool set_install_plugin(struct settings_state *st, const char *source);

#endif
