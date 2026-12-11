// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/internal.h"

#include "ui/settings/hist.h"
#include "ui/settings/uploaders.h"
#include "ui/settings/view.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t split_words(char *q, const char *delims, char **words, size_t cap) {
	size_t n = 0;
	char *save = NULL;
	for (char *w = strtok_r(q, delims, &save); w && n < cap; w = strtok_r(NULL, delims, &save))
		words[n++] = w;
	return n;
}

static bool matches(const char *hay, const char *needle) {
	return hay && strcasestr(hay, needle);
}

static bool row_matches(const struct set_row *r, const char *word, const char *text) {
	if (text) return matches(text, word) || matches(r->hint, word) || matches(r->page, word);
	if (matches(r->key, word) || matches(r->label, word) || matches(r->hint, word) ||
		matches(r->page, word))
		return true;
	if (set_row_has_icons(r)) return false;
	for (size_t i = 0; i < r->n_choices; i++)
		if (matches(r->choices[i], word)) return true;
	return false;
}

void settings_filter(struct settings_state *st) {
	st->results.n = 0;
	char q[UI_TEXT_MAX];
	snprintf(q, sizeof q, "%s", st->search.buf);
	char *words[16];
	size_t n = split_words(q, " .\t", words, 16);
	if (n == 0) return;
	for (size_t i = 0; i < st->all.n; i++) {
		struct set_row *r = st->all.rows[i];
		if (r->custom || r->scratch) continue;
		size_t k = 0;
		const char *text = set_hist_row_text(st, r);
		while (k < n && row_matches(r, words[k], text))
			k++;
		if (k == n) set_page_push(&st->results, r);
	}
}

size_t set_page_matches(const struct settings_state *st, size_t page) {
	size_t n = 0;
	for (size_t i = 0; i < st->results.n; i++)
		if (st->results.rows[i]->page == st->pages[page].title) n++;
	return n;
}

struct set_page *set_current_page(struct settings_state *st) {
	if (st->search.len > 0) return &st->results;
	return &st->pages[st->page < st->n_pages ? st->page : 0];
}

const char *set_value(struct settings_state *st, const struct set_row *r) {
	if (r->scratch) return set_scratch_value(st, r);
	return r->no_config ? NULL : config_get(&st->cfg, r->key);
}

const char *set_effective(struct settings_state *st, const struct set_row *r) {
	const char *v = set_value(st, r);
	if (v) return v;
	return r->info.def ? r->info.def : "";
}

bool set_is_custom(struct settings_state *st, const struct set_row *r) {
	if (r->scratch) return r->once_value != NULL;
	const char *v = set_value(st, r);
	return v && (!r->info.def || strcmp(v, r->info.def) != 0);
}

bool set_can_reset(struct settings_state *st, const struct set_row *r) {
	if (set_override_file(st, r, NULL, 0)) return false;
	return set_is_custom(st, r) || (r->info.state && set_value(st, r));
}

bool set_step_enabled(struct settings_state *st, const struct set_row *r, int dir) {
	const char *cur = set_effective(st, r);
	if (!cur[0] || strcmp(cur, "auto") == 0) return dir > 0;
	long n = strtol(cur, NULL, 10);
	if (dir > 0) return n < r->info.hi;
	return n > r->info.lo || r->info.allow_auto;
}

static bool in_list(const char *list, const char *v) {
	size_t n = strlen(v);
	for (const char *p = list;;) {
		const char *e = strchr(p, ',');
		size_t len = e ? (size_t)(e - p) : strlen(p);
		if (len == n && strncmp(p, v, n) == 0) return true;
		if (!e) return false;
		p = e + 1;
	}
}

const char *set_inactive_reason(struct settings_state *st, const struct set_row *r) {
	if (!r->dep) return NULL;
	struct set_row *other = set_find_row(st, r->dep->needs);
	if (!other) return NULL;
	const char *up = set_inactive_reason(st, other);
	if (up) return up;
	const char *v = config_alias_target(&other->info, set_effective(st, other));
	return in_list(r->dep->values, v) ? NULL : r->dep->reason;
}

void set_default_text(const struct set_row *r, char *out, size_t n) {
	const char *def = r->info.def ? r->info.def : "";
	if (r->info.kind == CFG_KIND_BOOL)
		snprintf(out, n, "%s", strcmp(def, "true") == 0 ? "on" : "off");
	else if (!def[0])
		snprintf(out, n, "%s", r->empty_label ? r->empty_label : "empty");
	else
		snprintf(out, n, "%s", def);
}

size_t set_dd_count(const struct set_row *r) {
	return r->n_choices + (r->info.allow_empty ? 1 : 0);
}

const char *set_dd_value(const struct set_row *r, size_t i) {
	if (r->info.allow_empty) {
		if (i == 0) return "";
		i--;
	}
	return i < r->n_choices ? r->choices[i] : "";
}

const char *set_dd_label(const struct set_row *r, size_t i) {
	const char *v = set_dd_value(r, i);
	for (size_t k = 0; v[0] && r->choice_labels && r->choice_labels[k] && k < r->n_choices; k++)
		if (strcmp(r->choices[k], v) == 0) return r->choice_labels[k];
	return v[0] ? v : r->empty_label ? r->empty_label
									 : "none";
}

size_t set_dd_index_of(struct settings_state *st, const struct set_row *r) {
	const char *v = config_alias_target(&r->info, set_effective(st, r));
	for (size_t i = 0; i < set_dd_count(r); i++)
		if (strcmp(set_dd_value(r, i), v) == 0) return i;
	if (!v[0] || !r->info.open_values || set_push_choice((struct set_row *)r, v) != 0) return 0;
	return set_dd_count(r) - 1;
}

void set_popup_refilter(struct settings_state *st) {
	struct set_page *p = set_current_page(st);
	st->popup_map_n = 0;
	if (st->popup_row >= p->n) return;
	struct set_row *r = p->rows[st->popup_row];
	size_t n = set_dd_count(r);
	if (st->popup_map_cap < n) {
		size_t *m = realloc(st->popup_map, n * sizeof *m);
		if (!m) return;
		st->popup_map = m;
		st->popup_map_cap = n;
	}
	char q[UI_TEXT_MAX];
	snprintf(q, sizeof q, "%s", st->popup_filter.buf);
	char *words[8];
	size_t nw = split_words(q, " \t", words, 8);
	for (size_t i = 0; i < n; i++) {
		size_t k = 0;
		const char *label = set_dd_label(r, i), *value = set_dd_value(r, i);
		while (k < nw && (matches(label, words[k]) || (value != label && matches(value, words[k]))))
			k++;
		if (k == nw) st->popup_map[st->popup_map_n++] = i;
	}
}
