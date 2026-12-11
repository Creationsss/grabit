// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "config/config.h"

#include "config/internal.h"
#include "util/log.h"
#include "util/paths.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "vendor/tomlc99/toml.h"

bool cfg_state_enabled(struct config *cfg) {
	const char *v = config_get(cfg, "save_state");
	return !v || strcmp(v, "false") != 0;
}

static int state_read(struct config *c) {
	memset(c, 0, sizeof *c);
	const char *file = paths_state_file();
	FILE *f = fopen(file, "r");
	if (!f) return 1;
	char errbuf[256];
	toml_table_t *root = cfg_parse_file(f, errbuf, sizeof errbuf);
	if (!root) {
		log_warn("state %s could not be parsed (%s); ignoring", file, errbuf);
		return 1;
	}
	return cfg_flatten_root(root, c);
}

static int state_write_from(struct config *cfg) {
	if (!cfg_state_enabled(cfg)) return 0;
	struct config st = {0};
	for (size_t i = 0; i < cfg->n; i++) {
		if (!cfg_is_state_key(cfg->kvs[i].key)) continue;
		if (cfg_kv_upsert(&st, cfg->kvs[i].key, cfg->kvs[i].val) != 0) {
			config_free(&st);
			return -1;
		}
	}
	int rc = config_state_save(&st);
	config_free(&st);
	return rc;
}

static void config_state_overlay(struct config *cfg) {
	if (!cfg_state_enabled(cfg)) return;
	struct config st;
	if (state_read(&st) != 0) return;
	for (size_t i = 0; i < st.n; i++) {
		if (!cfg_is_state_key(st.kvs[i].key)) {
			log_debug("state: ignoring non-state key %s", st.kvs[i].key);
			continue;
		}
		(void)cfg_kv_upsert(cfg, st.kvs[i].key, st.kvs[i].val);
	}
	config_free(&st);
	cfg->overlaid = true;
}

int config_load_full(struct config *c) {
	if (config_load(c) != 0) return -1;
	config_state_overlay(c);
	return 0;
}

void config_state_migrate(struct config *cfg) {
	if (!cfg_state_enabled(cfg)) return;
	struct config st;
	int rc = state_read(&st);
	if (rc == 0) config_free(&st);
	if (rc != 1) return;

	bool any = false;
	for (size_t i = 0; i < cfg->n && !any; i++)
		any = cfg_is_state_key(cfg->kvs[i].key);
	if (!any) return;

	if (state_write_from(cfg) != 0) return;
	log_info("edit state moved to %s", paths_state_file());
}

int config_state_put(struct config *cfg, const char *const *keys,
					 const char *const *vals, size_t n) {
	for (size_t i = 0; i < n; i++) {
		if (config_set(cfg, keys[i], vals[i]) != 0) return -1;
	}
	if (!cfg_state_enabled(cfg)) return 0;
	struct config st;
	int rd = state_read(&st);
	if (rd < 0) return -1;
	if (rd != 0) memset(&st, 0, sizeof st);
	int rc = 0;
	for (size_t i = 0; i < n && rc == 0; i++) {
		const char *v = config_get(cfg, keys[i]);
		if (cfg_kv_upsert(&st, keys[i], v ? v : "") != 0) rc = -1;
	}
	if (rc == 0) rc = config_state_save(&st);
	config_free(&st);
	return rc;
}

int config_state_clear(struct config *cfg, const char *key) {
	if (!cfg_state_enabled(cfg)) return 0;
	struct config st;
	if (state_read(&st) != 0) return 0;
	int rc = 0;
	if (cfg_kv_remove(&st, key, false) > 0) rc = config_state_save(&st);
	config_free(&st);
	return rc;
}
