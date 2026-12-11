// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/icons/icons.h"
#include "ui/icons/internal.h"

#include "util/util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trim(char *s) {
	size_t n = grabit_rstrip(s, strlen(s));
	size_t lead = strspn(s, " \t\"'");
	if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
	n = strlen(s);
	while (n && (s[n - 1] == '"' || s[n - 1] == '\''))
		s[--n] = '\0';
}

static bool ini_value(const char *path, const char *section, const char *key, char *out,
					  size_t cap) {
	FILE *f = fopen(path, "r");
	if (!f) return false;
	char line[1024];
	bool in = false, found = false;
	size_t klen = strlen(key);
	while (!found && fgets(line, sizeof line, f)) {
		trim(line);
		if (line[0] == '[') {
			in = strncmp(line + 1, section, strlen(section)) == 0 &&
				 line[1 + strlen(section)] == ']';
			continue;
		}
		if (!in || strncmp(line, key, klen) != 0) continue;
		const char *p = line + klen;
		while (*p == ' ')
			p++;
		if (*p != '=') continue;
		snprintf(out, cap, "%s", p + 1);
		trim(out);
		found = out[0] != '\0';
	}
	fclose(f);
	return found;
}

static void push_theme(struct ui_icon_scan *s, const char *name, size_t len) {
	if (!len || len >= sizeof s->themes[0] || s->n_themes >= MAX_THEMES) return;
	for (size_t i = 0; i < s->n_themes; i++)
		if (strlen(s->themes[i]) == len && strncmp(s->themes[i], name, len) == 0) return;
	memcpy(s->themes[s->n_themes], name, len);
	s->themes[s->n_themes++][len] = '\0';
}

static void push_dir(char (*list)[PATH_CAP], size_t *n, const char *a, size_t alen,
					 const char *suffix) {
	if (*n >= MAX_BASES) return;
	int w = snprintf(list[*n], PATH_CAP, "%.*s%s", (int)alen, a, suffix);
	if (w > 0 && w < PATH_CAP) (*n)++;
}

static const char *abs_env(const char *name) {
	const char *v = getenv(name);
	return v && v[0] == '/' ? v : NULL;
}

static void find_bases(struct ui_icon_scan *s) {
	const char *home = abs_env("HOME");
	const char *dh = abs_env("XDG_DATA_HOME");
	if (dh)
		push_dir(s->bases, &s->n_bases, dh, strlen(dh), "/icons");
	else if (home)
		push_dir(s->bases, &s->n_bases, home, strlen(home), "/.local/share/icons");
	if (home) push_dir(s->bases, &s->n_bases, home, strlen(home), "/.icons");
	const char *dirs = getenv("XDG_DATA_DIRS");
	if (!dirs || !dirs[0]) dirs = "/usr/local/share:/usr/share";
	for (const char *p = dirs; *p;) {
		const char *e = strchr(p, ':');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		if (n && p[0] == '/') {
			push_dir(s->bases, &s->n_bases, p, n, "/icons");
			push_dir(s->pixmaps, &s->n_pixmaps, p, n, "/pixmaps");
		}
		if (!e) break;
		p = e + 1;
	}
}

static void user_theme(struct ui_icon_scan *s) {
	char path[PATH_CAP * 2], val[256];
	const char *home = abs_env("HOME");
	const char *ch = abs_env("XDG_CONFIG_HOME");
	char cfg[PATH_CAP];
	if (ch)
		snprintf(cfg, sizeof cfg, "%s", ch);
	else if (home)
		snprintf(cfg, sizeof cfg, "%s/.config", home);
	else
		return;
	static const char *const FILES[][3] = {
		{"gtk-3.0/settings.ini", "Settings", "gtk-icon-theme-name"},
		{"gtk-4.0/settings.ini", "Settings", "gtk-icon-theme-name"},
		{"kdeglobals", "Icons", "Theme"},
	};
	for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) {
		if (snprintf(path, sizeof path, "%s/%s", cfg, FILES[i][0]) >= (int)sizeof path) continue;
		if (ini_value(path, FILES[i][1], FILES[i][2], val, sizeof val)) {
			push_theme(s, val, strlen(val));
			return;
		}
	}
}

static void add_inherits(struct ui_icon_scan *s) {
	for (size_t t = 0; t < s->n_themes; t++) {
		char val[512];
		for (size_t b = 0; b < s->n_bases; b++) {
			char path[PATH_CAP];
			if (snprintf(path, sizeof path, "%s/%s/index.theme", s->bases[b], s->themes[t]) >=
				(int)sizeof path)
				continue;
			if (!ini_value(path, "Icon Theme", "Inherits", val, sizeof val)) continue;
			for (const char *p = val; *p;) {
				const char *e = strchr(p, ',');
				size_t n = e ? (size_t)(e - p) : strlen(p);
				push_theme(s, p, n);
				if (!e) break;
				p = e + 1;
			}
			break;
		}
	}
	push_theme(s, "hicolor", 7);
}

struct ui_icon_scan *ui_icons_prepare(void) {
	struct ui_icon_scan *s = calloc(1, sizeof *s);
	if (!s) return NULL;
	find_bases(s);
	user_theme(s);
	add_inherits(s);
	return s;
}
