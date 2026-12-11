// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "config/config.h"

#include "config/internal.h"
#include "notify/notify.h"
#include "ui/theme.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>

#include "vendor/tomlc99/toml.h"

static int seed_defaults(struct config *c) {
	static const char *const SEED[][2] = {
		{"default_action", "copy"}, {"notifications", "true"}, {"log.enabled", "true"}, {"also_save", "false"}, {"save_state", "true"}};
	for (size_t i = 0; i < sizeof SEED / sizeof SEED[0]; i++)
		if (cfg_kv_upsert(c, SEED[i][0], SEED[i][1]) != 0) return -1;
	return 0;
}

static void config_apply_runtime(struct config *c) {
	const char *v = config_get(c, "log.enabled");
	if (v && strcmp(v, "false") == 0) log_file_disable();

	v = config_get(c, "capture.backend");
	if (v && !getenv("GRABIT_CAPTURE_BACKEND"))
		setenv("GRABIT_CAPTURE_BACKEND", v, 1);

	grabit_ui_theme_init(c);
}

bool config_exists(void) {
	struct stat st;
	return stat(paths_config_file(), &st) == 0 && st.st_size > 0;
}

static int is_toml(const struct dirent *e) {
	size_t n = strlen(e->d_name);
	return e->d_name[0] != '.' && n > 5 && strcmp(e->d_name + n - 5, ".toml") == 0;
}

static void config_d_path(char *out, size_t n) {
	snprintf(out, n, "%s/config.d", paths_config_dir());
}

static void each_override(void (*fn)(const char *path, void *ud), void *ud) {
	char dir[PATH_MAX];
	config_d_path(dir, sizeof dir);
	struct dirent **ents = NULL;
	int n = scandir(dir, &ents, is_toml, alphasort);
	for (int i = 0; i < n; i++) {
		char path[PATH_MAX];
		if (snprintf(path, sizeof path, "%s/%s", dir, ents[i]->d_name) < (int)sizeof path)
			fn(path, ud);
		free(ents[i]);
	}
	free(ents);
	const char *env = getenv("GRABIT_CONFIG");
	char *list = env && env[0] ? strdup(env) : NULL;
	char *save = NULL;
	for (char *tok = list ? strtok_r(list, ":", &save) : NULL; tok; tok = strtok_r(NULL, ":", &save)) {
		char *path = paths_expand_tilde(tok);
		if (path) fn(path, ud);
		free(path);
	}
	free(list);
}

static void load_override(const char *path, void *ud) {
	struct config *c = ud;
	FILE *f = fopen(path, "r");
	if (!f) {
		if (!cfg_noticed(path, strerror(errno), true))
			log_warn("config: cannot read %s: %s", path, strerror(errno));
		return;
	}
	char err[256];
	toml_table_t *root = cfg_parse_file(f, err, sizeof err);
	if (!root) {
		if (!cfg_noticed(path, err, true)) log_warn("config: %s: %s; skipping it", path, err);
		return;
	}
	struct config file = {0};
	(void)cfg_flatten_table(root, "", &file);
	toml_free(root);
	char **grown = realloc(c->sources, (c->n_sources + 1) * sizeof *grown);
	char *copy = grown ? strdup(path) : NULL;
	if (grown) c->sources = grown;
	if (copy) {
		c->sources[c->n_sources++] = copy;
		for (size_t i = 0; i < file.n; i++)
			(void)cfg_kv_put(c, file.kvs[i].key, file.kvs[i].val, (unsigned)c->n_sources);
		c->overlaid = true;
	}
	config_free(&file);
}

int config_read(struct config *c) {
	memset(c, 0, sizeof *c);
	if (!config_exists()) return -1;
	FILE *f = fopen(paths_config_file(), "r");
	if (!f) return -1;
	char err[256];
	toml_table_t *root = cfg_parse_file(f, err, sizeof err);
	if (!root || cfg_flatten_root(root, c) != 0) return -1;
	each_override(load_override, c);
	return 0;
}

static void add_stamp(const char *path, void *ud) {
	*(int64_t *)ud += grabit_file_mtime_ns(path);
}

int64_t config_stamp(void) {
	char dir[PATH_MAX];
	config_d_path(dir, sizeof dir);
	int64_t stamp = grabit_file_mtime_ns(paths_config_file()) + grabit_file_mtime_ns(dir);
	each_override(add_stamp, &stamp);
	return stamp;
}

#define WATCH_MASK (IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM)

static void watch_dir_of(const char *path, void *ud) {
	char target[PATH_MAX];
	if (!realpath(path, target)) return;
	char *slash = strrchr(target, '/');
	if (!slash || slash == target) return;
	*slash = '\0';
	inotify_add_watch(*(int *)ud, target, WATCH_MASK);
}

void config_watch_add(int inotify_fd) {
	char dir[PATH_MAX];
	config_d_path(dir, sizeof dir);
	inotify_add_watch(inotify_fd, paths_config_dir(), WATCH_MASK);
	inotify_add_watch(inotify_fd, dir, WATCH_MASK);
	watch_dir_of(paths_config_file(), &inotify_fd);
	each_override(watch_dir_of, &inotify_fd);
}

static int load_base(struct config *c) {
	memset(c, 0, sizeof *c);

	const char *file = paths_config_file();
	const char *dir = paths_config_dir();
	if (paths_mkdir_p(dir, 0755) != 0) {
		log_error("mkdir %s: %s", dir, strerror(errno));
		return -1;
	}

	bool first_run = !config_exists();
	if (first_run) {
		if (seed_defaults(c) != 0) goto oom;
		if (config_save(c) != 0) {
			log_error("could not write default config to %s: %s", file, strerror(errno));
			config_free(c);
			return -1;
		}
		log_info("wrote default config to %s", file);
		return 0;
	}

	FILE *f = fopen(file, "r");
	if (!f) {
		log_error("open(%s): %s", file, strerror(errno));
		return -1;
	}
	char errbuf[256];
	toml_table_t *root = cfg_parse_file(f, errbuf, sizeof errbuf);
	if (!root) {
		log_error("%s: %s", file, errbuf);
		log_error("using built-in defaults for this run; fix the file or move it "
				  "aside, then run `grabit get` to check it");
		char body[512];
		snprintf(body, sizeof body, "%s\n%s\nusing defaults until it parses", file,
				 errbuf);
		notify_send(&(struct notify_opts){
			.summary = "Config could not be read",
			.body = body,
			.force = true,
		});
		if (seed_defaults(c) != 0) goto oom;
		c->unparsed = true;
		return 0;
	}
	return cfg_flatten_root(root, c);

oom:
	log_error("out of memory");
	config_free(c);
	return -1;
}

int config_load(struct config *c) {
	if (load_base(c) != 0) return -1;
	each_override(load_override, c);
	config_apply_runtime(c);
	return 0;
}
