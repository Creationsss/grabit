// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_APP_SOURCE_INTERNAL_H
#define GRABIT_APP_SOURCE_INTERNAL_H

#include <stdbool.h>

#include "app/args.h"
#include "capture/save.h"
#include "config/config.h"
#include "region/edit_persist.h"

struct template_ctx;

int gapp_resolve_save_opts(const struct args *a, struct config *cfg,
						   struct grabit_save_opts *out);
char *gapp_fail_with(int *status, int code);
char *gapp_discard_capture(char *path, const char *summary, bool keep);
struct edit_choices gapp_load_edit_choices(struct config *cfg);
bool gapp_want_edit_window(const struct args *a, struct config *cfg);
char *gapp_build_capture_path(const struct args *a, struct config *cfg,
							  enum action eff, bool *is_temp, bool *existed,
							  const struct grabit_save_opts *opts,
							  const struct template_ctx *name);

#endif
