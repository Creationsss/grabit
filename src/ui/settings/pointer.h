// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_SETTINGS_POINTER_H
#define GRABIT_SETTINGS_POINTER_H

#include "ui/settings/input.h"

#include <stdbool.h>
#include <stddef.h>

bool set_row_clicks(const struct set_row *r);
size_t set_captured_row(struct settings_state *st, double bx, double by);

#endif
