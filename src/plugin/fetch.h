// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_PLUGIN_FETCH_H
#define GRABIT_PLUGIN_FETCH_H

#include <time.h>

enum plugin_fetch_result {
	PLUGIN_FETCH_OK,
	PLUGIN_FETCH_NOT_MODIFIED,
	PLUGIN_FETCH_FAIL,
};

enum plugin_fetch_result plugin_fetch_binary(const char *url, const char *dst,
											 const char *sha256, time_t if_modified_since);

#endif
