// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_UPLOADERS_H
#define GRABIT_UI_SETTINGS_UPLOADERS_H

#include "ui/settings_internal.h"

#include <stdbool.h>
#include <stddef.h>

void set_refresh_uploaders(struct settings_state *st);
void set_remove_uploader_ask(struct settings_state *st, struct set_row *r);
bool set_add_sxcu(struct settings_state *st, const char *path_or_uri);
struct set_row *set_sxcu_row(struct settings_state *st);
void set_test_upload(struct settings_state *st, struct set_row *r);
bool set_service_ready(struct settings_state *st, const char *service, const char *none,
					   const char *where);
bool set_tests_poll(struct settings_state *st);
void set_tests_free(struct settings_state *st);
int set_add_upload_rows(struct settings_state *st, struct set_page *p);
void set_scratch_write(struct settings_state *st, struct set_row *r, const char *value);
const char *set_scratch_value(struct settings_state *st, const struct set_row *r);
bool set_upload_busy(const struct settings_state *st);
bool set_upload_poll(struct settings_state *st);
void set_upload_free(struct settings_state *st);
char *set_upload_overlay(const struct set_upq *q, size_t files);

#endif
