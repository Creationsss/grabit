// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "config/config.h"

#include "app/args.h"
#include "config/internal.h"
#include "util/log.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cmd_get(int argc, char **argv) {
	if (args_wants_help(argc, argv)) {
		puts("usage: grabit get [<key>] [--show-secrets]");
		return 0;
	}
	bool reveal = false;
	const char *key = NULL;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--show-secrets") == 0)
			reveal = true;
		else if (!key)
			key = argv[i];
		else {
			log_error("usage: grabit get [<key>] [--show-secrets]");
			return 2;
		}
	}
	struct config c;
	if (config_load_full(&c) != 0) return 1;

	int rc = 0;
	if (!key) {
		if (c.n > 1) qsort(c.kvs, c.n, sizeof *c.kvs, gcfg_cmp_kv);
		bool hid = false;
		for (size_t i = 0; i < c.n; i++) {
			if (!c.kvs[i].val[0]) continue;
			bool hide = !reveal && cfg_key_is_secret(c.kvs[i].key);
			hid |= hide;
			printf("%s = %s\n", c.kvs[i].key, hide ? "<hidden>" : c.kvs[i].val);
		}
		if (hid) log_info("secrets hidden; --show-secrets reveals them");
	} else {
		const char *v = config_get(&c, key);
		if (v) {
			puts(!reveal && cfg_key_is_secret(key) ? "<hidden>" : v);
		} else if (!cfg_key_is_known(key)) {
			cfg_help_report_unknown_key(key);
			rc = 2;
		} else {
			log_error("not set: `%s`", key);
			rc = 1;
		}
	}
	config_free(&c);
	return rc;
}

static int cfg_unset_key(const char *key, const char *given, bool known) {
	struct config c;
	if (config_load(&c) != 0) return 1;
	if (!cfg_writable(&c)) return 1;

	int rc = 0;
	const char *over = config_source(&c, key);
	bool found = cfg_kv_remove(&c, key, false) > 0;
	if (cfg_is_state_key(key)) {
		(void)config_state_clear(&c, key);
		found = true;
	}
	if (!found && !known) {
		cfg_help_report_unknown_key(given);
		rc = 2;
	} else if (!found) {
		log_info("%s was not set", key);
	} else if (cfg_persist(&c, key, NULL, false) != 0) {
		log_error("could not save config");
		rc = 1;
	} else if (strcmp(key, given) != 0) {
		log_info("unset %s (%s)", given, key);
	} else {
		log_info("unset %s", key);
	}
	if (rc == 0 && over) {
		log_warn("%s is still set in %s, which is applied after config.toml; remove it there", key,
				 over);
		rc = 1;
	}
	config_free(&c);
	return rc;
}

static int unset_named(const char *key) {
	const char *canon = cfg_canonical_key(key);
	bool known = cfg_key_is_known(canon);
	return cfg_unset_key(known ? canon : key, key, known);
}

int cmd_unset(int argc, char **argv) {
	if (args_wants_help(argc, argv)) {
		puts("usage: grabit unset <key>");
		return 0;
	}
	if (argc != 1) {
		log_error("usage: grabit unset <key>");
		return 2;
	}
	return unset_named(argv[0]);
}

bool config_key_known(const char *key) {
	return cfg_key_is_known(cfg_canonical_key(key));
}

const char *config_suggest_key(const char *key) {
	return cfg_help_suggest_key(key);
}

int config_remove_key(const char *key) {
	return unset_named(key) == 0 ? 0 : -1;
}

int config_write_key(const char *key, const char *value) {
	const char *canon = cfg_canonical_key(key);
	if (!cfg_key_is_known(canon)) {
		cfg_help_report_unknown_key(key);
		return -1;
	}
	struct config c;
	if (config_load(&c) != 0) return -1;
	const char *over = config_source(&c, canon);
	if (over) {
		log_error("%s sets this and is applied after config.toml; change it there", over);
		config_free(&c);
		return -1;
	}
	if (value) return cfg_store(&c, canon, value) == 0 ? 0 : -1;
	config_free(&c);
	return cfg_unset_key(canon, key, true) == 0 ? 0 : -1;
}
