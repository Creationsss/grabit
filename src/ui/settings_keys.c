// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings_internal.h"

#include "ui/settings_uploaders.h"
#include "upload/sxcu.h"
#include "util/util.h"
#include "wl/wl.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct set_dep DEPS[] = {
	{"filename_preset", "filename", "", "Not used while a filename template is set"},
	{"recording.crf", "recording.format", "mp4,webm", "Only used for mp4 and webm recordings"},
	{"recording.preset", "recording.format", "mp4", "Only used for mp4 recordings"},
	{"recording.tune", "recording.format", "mp4", "Only used for mp4 recordings"},
	{"capture.hdr", "format", "png", "Only used for png screenshots"},
	{"png.level", "format", "png", "Only used for png screenshots"},
	{"jpeg.quality", "format", "jpeg", "Only used for jpeg screenshots"},
	{"webp.lossless", "format", "webp", "Only used for webp screenshots"},
	{"webp.quality", "webp.lossless", "false", "Not used while WebP lossless is on"},
	{"sound.player", "sound.enabled", "true", "Turn on Shutter sound to use this"},
	{"sound.file", "sound.enabled", "true", "Turn on Shutter sound to use this"},
	{"region.snap_animation", "region.window_snap", "true", "Turn on Snap to windows to use this"},
	{"preview.size", "preview.enabled", "true", "Turn on Preview card to use this"},
	{"preview.position", "preview.enabled", "true", "Turn on Preview card to use this"},
	{"preview.output", "preview.enabled", "true", "Turn on Preview card to use this"},
	{"preview.dismiss_secs", "preview.enabled", "true", "Turn on Preview card to use this"},
	{"translate.url", "translate.backend", "libretranslate,deepl", "Not used by trans"},
	{"translate.api_key", "translate.backend", "libretranslate,deepl", "Not used by trans"},
};

static void humanize(const char *key, char *out, size_t n) {
	const char *leaf = strrchr(key, '.');
	leaf = leaf ? leaf + 1 : key;
	snprintf(out, n, "%s", leaf);
	for (char *p = out; *p; p++)
		if (*p == '_') *p = ' ';
	if (out[0]) out[0] = (char)toupper((unsigned char)out[0]);
}

int set_page_push(struct set_page *p, struct set_row *r) {
	if (p->n == p->cap) {
		size_t cap = p->cap ? p->cap * 2 : 16;
		struct set_row **nr = realloc(p->rows, cap * sizeof *nr);
		if (!nr) return -1;
		p->rows = nr;
		p->cap = cap;
	}
	p->rows[p->n++] = r;
	return 0;
}

struct set_row *set_find_row(struct settings_state *st, const char *key) {
	for (size_t i = 0; i < st->all.n; i++)
		if (strcmp(st->all.rows[i]->key, key) == 0) return st->all.rows[i];
	return NULL;
}

int set_push_choice(struct set_row *r, const char *v) {
	if (r->n_choices == r->choices_cap) {
		size_t n = r->choices_cap ? r->choices_cap * 2 : 8;
		char **nc = realloc(r->choices, n * sizeof *nc);
		if (!nc) return -1;
		r->choices = nc;
		r->choices_cap = n;
	}
	char *d = strdup(v);
	if (!d) return -1;
	r->choices[r->n_choices++] = d;
	return 0;
}

static int add_choice(struct set_row *r, const char *v) {
	for (size_t i = 0; i < r->n_choices; i++)
		if (strcmp(r->choices[i], v) == 0) return 0;
	return set_push_choice(r, v);
}

static void add_uploaders(struct set_row *r) {
	char **names = NULL;
	size_t n = 0;
	if (sxcu_dir_list(&names, &n) != 0) return;
	for (size_t i = 0; i < n; i++) {
		add_choice(r, names[i]);
		free(names[i]);
	}
	free(names);
}

void set_fill_choices(struct settings_state *st, struct set_row *r) {
	if (r->info.kind != CFG_KIND_ENUM || r->info.values_src == CFG_VALUES_ICONS) return;
	for (size_t i = 0; r->info.values && r->info.values[i]; i++)
		add_choice(r, r->info.values[i]);
	switch (r->info.values_src) {
	case CFG_VALUES_FIXED:
		r->empty_label = "none";
		break;
	case CFG_VALUES_OUTPUTS:
		r->empty_label = "primary monitor";
		for (size_t i = 0; i < st->wls->n_outputs; i++) {
			const struct grabit_output *o = st->wls->outputs[i];
			if (!o->dead && o->name) add_choice(r, o->name);
		}
		break;
	case CFG_VALUES_UPLOADERS:
		r->empty_label = "not set";
		add_uploaders(r);
		break;
	case CFG_VALUES_ICONS:
		break;
	}
}

struct set_row *set_new_row(struct settings_state *st, const char *key,
							const char *label, const char *hint) {
	struct set_row *existing = set_find_row(st, key);
	if (existing) return existing;
	struct set_row *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	r->key = key;
	r->hint = hint;
	if (config_key_info(key, &r->info) != 0) {
		free(r);
		return NULL;
	}
	if (label)
		snprintf(r->label, sizeof r->label, "%s", label);
	else
		humanize(key, r->label, sizeof r->label);
	set_fill_choices(st, r);
	if (r->info.secret) r->aux = AUX_EYE;
	if (r->info.kind == CFG_KIND_KEYBIND) r->aux = AUX_RECORD;
	if (strcmp(key, "edit.color") == 0) r->aux = AUX_SWATCH;
	for (size_t i = 0; i < sizeof DEPS / sizeof *DEPS; i++)
		if (strcmp(DEPS[i].key, key) == 0) r->dep = &DEPS[i];
	if (set_page_push(&st->all, r) != 0) {
		free(r);
		return NULL;
	}
	return r;
}

struct set_row *set_extra_row(struct settings_state *st, struct set_page *p, const char *key,
							  const char *label, const char *hint) {
	struct set_row *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	r->key = key;
	snprintf(r->label, sizeof r->label, "%s", label);
	r->hint = hint;
	r->info.kind = CFG_KIND_TEXT;
	r->no_config = true;
	if (set_page_push(&st->all, r) != 0) {
		free(r);
		return NULL;
	}
	return set_page_push(p, r) == 0 ? r : NULL;
}

struct set_row *set_sxcu_row(struct settings_state *st) {
	return set_submit_row(st, set_add_sxcu);
}
