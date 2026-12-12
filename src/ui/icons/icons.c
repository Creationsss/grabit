// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/icons/icons.h"
#include "ui/icons/internal.h"

#include "util/paths.h"
#include "util/util.h"

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define OTHER_THEME_RANK 100
#define PIXMAP_RANK 200

static const char *const CONTEXTS[] = {"apps", "devices", "actions", "status",
									   "places", "categories", "legacy", NULL};

static uint64_t hash_name(const char *s, size_t n) {
	uint64_t h = 1469598103934665603ull;
	for (size_t i = 0; i < n; i++)
		h = (h ^ (unsigned char)s[i]) * 1099511628211ull;
	return h;
}

static size_t *find_slot(const struct ui_icons *ix, const char *name, size_t len) {
	if (!ix->n_slots) return NULL;
	size_t mask = ix->n_slots - 1;
	for (size_t i = hash_name(name, len) & mask;; i = (i + 1) & mask) {
		size_t *slot = &ix->slots[i];
		if (!*slot) return slot;
		const char *have = ix->v[*slot - 1].name;
		if (strlen(have) == len && memcmp(have, name, len) == 0) return slot;
	}
}

static int grow_slots(struct ui_icons *ix) {
	size_t n = ix->n_slots ? ix->n_slots * 2 : 4096;
	size_t *slots = calloc(n, sizeof *slots);
	if (!slots) return -1;
	free(ix->slots);
	ix->slots = slots;
	ix->n_slots = n;
	for (size_t i = 0; i < ix->n; i++)
		*find_slot(ix, ix->v[i].name, strlen(ix->v[i].name)) = i + 1;
	return 0;
}

static void add_icon(struct ui_icons *ix, const char *name, size_t len, const char *path,
					 int rank) {
	if ((ix->n + 1) * 2 > ix->n_slots && grow_slots(ix) != 0) return;
	size_t *slot = find_slot(ix, name, len);
	if (*slot) {
		struct ui_icon_entry *e = &ix->v[*slot - 1];
		if (rank >= e->rank) return;
		char *p = strdup(path);
		if (!p) return;
		free(e->path);
		e->path = p;
		e->rank = rank;
		return;
	}
	if (ix->n == ix->cap) {
		size_t cap = ix->cap ? ix->cap * 2 : 1024;
		struct ui_icon_entry *v = realloc(ix->v, cap * sizeof *v);
		if (!v) return;
		ix->v = v;
		ix->cap = cap;
	}
	char *n = strndup(name, len), *p = strdup(path);
	if (!n || !p) {
		free(n);
		free(p);
		return;
	}
	ix->v[ix->n] = (struct ui_icon_entry){n, p, rank};
	*slot = ++ix->n;
}

static int theme_rank(const struct ui_icon_scan *s, const char *theme) {
	for (size_t i = 0; i < s->n_themes; i++)
		if (strcmp(s->themes[i], theme) == 0) return (int)i;
	return OTHER_THEME_RANK;
}

static bool is_context(const char *name) {
	for (size_t i = 0; CONTEXTS[i]; i++)
		if (strncmp(name, CONTEXTS[i], strlen(CONTEXTS[i])) == 0) return true;
	return false;
}

static bool is_dir(const char *dir, const struct dirent *e) {
	if (e->d_type == DT_DIR) return true;
	if (e->d_type != DT_LNK && e->d_type != DT_UNKNOWN) return false;
	char p[PATH_CAP];
	struct stat sb;
	return snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < (int)sizeof p && stat(p, &sb) == 0 &&
		   S_ISDIR(sb.st_mode);
}

static int size_of(const char *dir) {
	if (strcmp(dir, "scalable") == 0) return 0;
	return isdigit((unsigned char)dir[0]) ? atoi(dir) : -1;
}

static void scan_dir(struct ui_icons *ix, const char *dir, int depth, int base_rank, int size,
					 bool context) {
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		const char *dot = strrchr(e->d_name, '.');
		enum icon_kind kind = icon_kind(e->d_name);
		bool svg = kind == ICON_SVG, png = kind == ICON_PNG;
		char path[PATH_CAP];
		if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
		if (svg || png) {
			if (!context) continue;
			int sz = size < 0 ? 32 : size;
			int dist = abs(sz == 0 ? 0 : sz - 32);
			int rank = base_rank * 1000 + (svg ? dist / 4 : 200 + dist);
			add_icon(ix, e->d_name, (size_t)(dot - e->d_name), path, rank);
		} else if (depth > 0 && is_dir(dir, e)) {
			int sz = size_of(e->d_name);
			scan_dir(ix, path, depth - 1, base_rank, sz >= 0 ? sz : size,
					 context || is_context(e->d_name));
		}
	}
	closedir(d);
}

void ui_icons_run(const struct ui_icon_scan *s, struct ui_icons *ix) {
	for (size_t b = 0; b < s->n_bases; b++) {
		DIR *d = opendir(s->bases[b]);
		if (!d) continue;
		struct dirent *e;
		while ((e = readdir(d))) {
			if (e->d_name[0] == '.' || !is_dir(s->bases[b], e)) continue;
			char path[PATH_CAP];
			if (snprintf(path, sizeof path, "%s/%s", s->bases[b], e->d_name) >= (int)sizeof path)
				continue;
			scan_dir(ix, path, 3, theme_rank(s, e->d_name), -1, false);
		}
		closedir(d);
	}
	for (size_t p = 0; p < s->n_pixmaps; p++)
		scan_dir(ix, s->pixmaps[p], 0, PIXMAP_RANK, -1, true);
}

int ui_icons_scan(struct ui_icons *ix) {
	struct ui_icon_scan *s = ui_icons_prepare();
	if (!s) return -1;
	ui_icons_run(s, ix);
	free(s);
	return 0;
}

const char *ui_icons_path(const struct ui_icons *ix, const char *name) {
	size_t *slot = find_slot(ix, name, strlen(name));
	return slot && *slot ? ix->v[*slot - 1].path : NULL;
}

int ui_icons_sorted_names(const struct ui_icons *ix, const char ***out) {
	const char **names = malloc((ix->n ? ix->n : 1) * sizeof *names);
	if (!names) return -1;
	for (size_t i = 0; i < ix->n; i++)
		names[i] = ix->v[i].name;
	qsort(names, ix->n, sizeof *names, grabit_cmp_str);
	*out = names;
	return 0;
}

void ui_icons_free(struct ui_icons *ix) {
	for (size_t i = 0; i < ix->n; i++) {
		free(ix->v[i].name);
		free(ix->v[i].path);
	}
	free(ix->v);
	free(ix->slots);
	*ix = (struct ui_icons){0};
}
