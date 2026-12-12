// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_CONFIG_PATCH_LINES_H
#define GRABIT_CONFIG_PATCH_LINES_H

#include <stdbool.h>
#include <stddef.h>

struct line {
	const char *p;
	size_t len;
};

void cfg_trim(const char **p, size_t *len);
bool cfg_line_is_section(const struct line *l, char *out, size_t cap);
bool cfg_line_key(const struct line *l, const char *section, char *out, size_t cap);
size_t cfg_value_end(const char *p, size_t len);
int cfg_split_lines(char *text, size_t len, struct line **out, size_t *n_out);

#endif
