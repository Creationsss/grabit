// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_PATHS_H
#define GRABIT_PATHS_H

#include <stdbool.h>

#include <stddef.h>
#include <sys/types.h>

struct config;
struct template_ctx;

const char *paths_config_dir(void);
const char *paths_config_file(void);
const char *paths_state_dir(void);
const char *paths_state_file(void);

int paths_mkdir_p(const char *path, mode_t mode);
char *paths_temp_file(const char *name);

int paths_atomic_write(const char *path, const void *buf, size_t len);

enum paths_dest {
	PATHS_DEST_TEMP,
	PATHS_DEST_PICTURES,
	PATHS_DEST_VIDEOS,
};

char *paths_expand_tilde(const char *p);
char *paths_output_at(const char *path);
char *paths_build_output(struct config *cfg, const char *cli_template,
						 const char *extension, enum paths_dest dest,
						 const struct template_ctx *ctx);
void paths_release_reserved(const char *path);
bool paths_uses_window(struct config *cfg, const char *cli_template);

#endif
