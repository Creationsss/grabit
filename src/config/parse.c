// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "config/config.h"

#include "config/internal.h"
#include "util/log.h"
#include "util/util.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vendor/tomlc99/toml.h"

static char *g_noticed[64];
static size_t g_n_noticed;

bool cfg_noticed(const char *key, const char *val, bool add) {
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	char buf[512];
	snprintf(buf, sizeof buf, "%s=%s", key, val ? val : "");
	bool seen = false;
	pthread_mutex_lock(&lock);
	for (size_t i = 0; i < g_n_noticed && !seen; i++)
		seen = strcmp(g_noticed[i], buf) == 0;
	if (!seen && add && g_n_noticed < sizeof g_noticed / sizeof *g_noticed) {
		char *copy = strdup(buf);
		if (copy) g_noticed[g_n_noticed++] = copy;
	}
	pthread_mutex_unlock(&lock);
	return seen;
}

static void note_unknown(const char *full) {
	if (cfg_noticed(full, NULL, true)) return;
	const char *hint = cfg_help_suggest_key(full);
	if (hint)
		log_warn("config: unknown key `%s`; did you mean `%s`?", full, hint);
	else
		log_warn("config: unknown key `%s`; it has no effect", full);
}

static bool accept_value(const char *full, const char *val) {
	full = cfg_canonical_key(full);
	if (!cfg_key_is_known(full)) {
		note_unknown(full);
		return true;
	}
	bool repeat = cfg_noticed(full, val, false);
	if (repeat) log_mute(true);
	int rc = cfg_validate_value(full, val);
	if (repeat) log_mute(false);
	if (rc == 0) return true;
	if (!repeat) {
		cfg_noticed(full, val, true);
		log_warn("config: ignoring %s = %s; using the default", full, val);
	}
	return false;
}

int cfg_flatten_table(toml_table_t *t, const char *prefix, struct config *c) {
	for (int i = 0;; i++) {
		const char *k = toml_key_in(t, i);
		if (!k) break;

		char *full = NULL;
		if (prefix && prefix[0]) {
			if (grabit_xasprintf(&full, "%s.%s", prefix, k) != 0) return -1;
		} else {
			full = strdup(k);
			if (!full) return -1;
		}

		toml_datum_t s = toml_string_in(t, k);
		if (s.ok) {
			int rc = accept_value(full, s.u.s) ? cfg_upsert_normalized(c, full, s.u.s) : 0;
			free(s.u.s);
			free(full);
			if (rc != 0) return -1;
			continue;
		}

		char buf[32];
		const char *v = NULL;
		toml_datum_t b = toml_bool_in(t, k), n;
		if (b.ok) {
			v = b.u.b ? "true" : "false";
		} else if ((n = toml_int_in(t, k)).ok) {
			snprintf(buf, sizeof buf, "%lld", (long long)n.u.i);
			v = buf;
		}
		if (v) {
			int rc = accept_value(full, v) ? cfg_kv_upsert(c, full, v) : 0;
			free(full);
			if (rc != 0) return -1;
			continue;
		}

		toml_table_t *sub = toml_table_in(t, k);
		if (sub) {
			int rc = cfg_flatten_table(sub, full, c);
			free(full);
			if (rc != 0) return -1;
			continue;
		}

		log_warn("dropping unsupported config value at %s", full);
		free(full);
	}
	return 0;
}
toml_table_t *cfg_parse_file(FILE *f, char *err, size_t n) {
	toml_table_t *root = toml_parse_file(f, err, (int)n);
	fclose(f);
	return root;
}

int cfg_flatten_root(toml_table_t *root, struct config *c) {
	int rc = cfg_flatten_table(root, "", c);
	toml_free(root);
	if (rc != 0) config_free(c);
	return rc;
}
