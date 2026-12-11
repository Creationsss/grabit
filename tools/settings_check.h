// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_TOOLS_SETTINGS_CHECK_H
#define GRABIT_TOOLS_SETTINGS_CHECK_H

#include "ui/settings/internal.h"
#include "ui/window.h"

#include <stdbool.h>

extern char sc_root[256];
extern struct settings_state sc_st;
extern struct ui_window sc_win;

void sc_check(bool ok, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sc_write_file(const char *path, const char *text);
void sc_write_config(const char *text);
void sc_open_settings(const char *config);

void sc_check_upload_page(void);
void sc_check_history(void);
void sc_check_media(void);

#endif
