// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include <stdbool.h>

#ifndef GRABIT_PLUGIN_DISPATCH_H
#define GRABIT_PLUGIN_DISPATCH_H

char **plugin_dispatch_argv(const char *name, char *path, int argc, char **argv,
							bool strip_pin, char **captured);

int plugin_dispatch_pin(const char *name, int argc, char **argv, bool quiet);

#endif
