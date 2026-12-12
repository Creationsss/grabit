// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_SETTINGS_MEDIA_H
#define GRABIT_SETTINGS_MEDIA_H

#include "ui/settings/grid/grid.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define MEDIA_MAX_ARGS 40

bool media_is_url(const char *s);
bool media_ends_with(const char *s, const char *ext);
bool media_read_meta(const char *id, struct media_info *info);
size_t media_ff_argv(char **argv, const char *ffmpeg, const char *const *pre, const char *src,
					 char *fsrc, size_t n, const char *const *tail);
pid_t media_spawn_ff(char *const argv[], int out, int err);
void media_stop_reap(pid_t pid);
int media_grab(const char *ffmpeg, const char *src, const char *dest, int max, int timeout_ms,
			   atomic_bool *stop, struct media_info *info);

#endif
