// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_APP_H
#define GRABIT_APP_H

#include <stdbool.h>

#include "app/args.h"
#include "capture/save.h"
#include "config/config.h"

int gapp_print_version(void);
int gapp_print_help(void);
int gapp_print_help_topics(void);
int gapp_help_topic(const char *name);

void gapp_maybe_show_preview(struct config *cfg, const char *image_path,
							 const char *caption, const char *click_open);
char *gapp_capture_to_file(const struct args *a, struct config *cfg,
						   enum action eff, bool *is_temp, struct rect *out_rect,
						   int *status);

char *gapp_acquire_source(const struct args *a, struct config *cfg,
						  enum action eff, bool *is_temp, struct rect *out_rect,
						  int *status);
void gapp_release_source(char *path, bool is_temp);
void gapp_notify_fail(const char *summary, const char *body);
struct grabit_wl_state;
bool gapp_wl_connect(struct grabit_wl_state *s);
void gapp_clear_tmpfile(void);
void gapp_unlink_tmpfile(void);

int gapp_run_upload(struct config *cfg, const struct args *a);
int gapp_run_copy(struct config *cfg, const struct args *a);
int gapp_run_output(struct config *cfg, const struct args *a);
int gapp_run_ocr(struct config *cfg, const struct args *a);
int gapp_run_pin(struct config *cfg, const struct args *a);

int gapp_try_dispatch_plugin(const char *name, int argc, char **argv);
typedef int (*gapp_command_fn)(int argc, char **argv);
gapp_command_fn gapp_find_command(const char *name);
bool gapp_name_is_reserved(const char *name);
void gapp_print_command_names(void);
char *gapp_plugin_capture(const char *name, int argc, char **argv);

#endif
