// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/internal.h"

#include "capture/backend/backend.h"
#include "region/keys/keybinds.h"
#include "ui/settings/jobs.h"
#include "ui/settings/uploaders.h"
#include "upload/sxcu.h"
#include "util/util.h"
#include "wl/wl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void clear_choices(struct set_row *r) {
	for (size_t i = 0; i < r->n_choices; i++)
		free(r->choices[i]);
	r->n_choices = 0;
}

static void free_row(struct set_row *r) {
	clear_choices(r);
	free(r->choices);
	free(r->owned_key);
	free(r->owned_hint);
	free(r->once_value);
	free(r);
}

static bool list_has(const struct set_row *r, const struct set_list *l, const char *name) {
	size_t pre = strlen(l->prefix), n = strlen(name);
	return strncmp(r->key, l->prefix, pre) == 0 && strncmp(r->key + pre, name, n) == 0 &&
		   strcmp(r->key + pre + n, l->suffix) == 0;
}

static void describe_row(struct settings_state *st, const struct set_list *l, struct set_row *r,
						 const char *name) {
	free(r->owned_hint);
	r->owned_hint = NULL;
	r->button = l->button;
	l->describe(st, r, name);
	r->hint = r->owned_hint ? r->owned_hint : l->unreadable;
}

static struct set_row *list_row(struct settings_state *st, const struct set_list *l,
								const char *name, const char *page) {
	struct set_row *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	if (grabit_xasprintf(&r->owned_key, "%s%s%s", l->prefix, name, l->suffix) != 0) {
		free(r);
		return NULL;
	}
	r->key = r->owned_key;
	r->no_config = true;
	snprintf(r->label, sizeof r->label, "%s", name);
	r->info.kind = CFG_KIND_TEXT;
	r->section = l->section;
	r->page = page;
	r->action = l->action;
	for (size_t k = 0; k < SET_ALT_BTNS; k++)
		r->alt[k].action = l->alt[k];
	describe_row(st, l, r, name);
	return r;
}

static void drop_from_all(struct settings_state *st, const struct set_row *r) {
	size_t w = 0;
	for (size_t i = 0; i < st->all.n; i++)
		if (st->all.rows[i] != r) st->all.rows[w++] = st->all.rows[i];
	st->all.n = w;
}

static size_t index_of(const struct set_page *p, const struct set_row *r) {
	for (size_t i = 0; r && i < p->n; i++)
		if (p->rows[i] == r) return i;
	return SET_NONE;
}

static void sync_rows(struct settings_state *st, struct set_page *p, const struct set_list *l,
					  char **names, size_t n, struct set_row **keep[2]) {
	size_t start = 0;
	while (start < p->n && p->rows[start]->action != l->action)
		start++;
	struct set_row **fresh = calloc(n ? n : 1, sizeof *fresh);
	if (!fresh) return;
	for (size_t i = 0; i < n; i++) {
		for (size_t j = start; j < p->n && !fresh[i]; j++)
			if (p->rows[j] && list_has(p->rows[j], l, names[i])) {
				fresh[i] = p->rows[j];
				p->rows[j] = NULL;
				describe_row(st, l, fresh[i], names[i]);
			}
		if (fresh[i]) continue;
		fresh[i] = list_row(st, l, names[i], p->title);
		if (fresh[i] && set_page_push(&st->all, fresh[i]) != 0) {
			free_row(fresh[i]);
			fresh[i] = NULL;
		}
	}
	for (size_t j = start; j < p->n; j++) {
		struct set_row *gone = p->rows[j];
		if (!gone) continue;
		for (size_t k = 0; k < 2; k++)
			if (*keep[k] == gone) *keep[k] = NULL;
		drop_from_all(st, gone);
		free_row(gone);
	}
	p->n = start;
	for (size_t i = 0; i < n; i++) {
		if (!fresh[i] || set_page_push(p, fresh[i]) == 0) continue;
		drop_from_all(st, fresh[i]);
		free_row(fresh[i]);
	}
	free(fresh);
}

void set_sync_list(struct settings_state *st, size_t page, const struct set_list *l,
				   char **names, size_t n) {
	if (page >= st->n_pages) return;
	struct set_page *cur = set_current_page(st);
	struct set_row *focus = st->focus < cur->n ? cur->rows[st->focus] : NULL;
	struct set_row *popup = st->popup != POPUP_NONE && st->popup_row < cur->n
								? cur->rows[st->popup_row]
								: NULL;
	bool had_popup = popup != NULL;
	sync_rows(st, &st->pages[page], l, names, n, (struct set_row * *[2]){&focus, &popup});
	if (st->search.len > 0) settings_filter(st);
	cur = set_current_page(st);
	size_t f = index_of(cur, focus);
	if (f != SET_NONE)
		st->focus = f;
	else if (st->focus >= cur->n)
		st->focus = cur->n ? cur->n - 1 : 0;
	if (had_popup) {
		st->popup_row = index_of(cur, popup);
		if (st->popup_row == SET_NONE) {
			st->popup = POPUP_NONE;
			free(st->popup_arg);
			st->popup_arg = NULL;
		}
	}
	st->hover_row = st->press_row = st->tip_row = SET_NONE;
}

static void describe_uploader(struct settings_state *st, struct set_row *r, const char *name) {
	(void)st;
	struct sxcu_uploader u = {0};
	if (sxcu_dir_lookup(name, &u) != 0) return;
	if (u.request_url) grabit_xasprintf(&r->owned_hint, "uploads to %s", u.request_url);
	sxcu_free(&u);
}

static const struct set_list UPLOADER_LIST = {
	.action = set_remove_uploader_ask,
	.prefix = "",
	.suffix = ".sxcu",
	.section = "Installed uploaders",
	.button = "Remove",
	.unreadable = "could not read this uploader",
	.describe = describe_uploader,
};

void set_refresh_uploaders(struct settings_state *st) {
	for (size_t i = 0; i < st->all.n; i++) {
		struct set_row *r = st->all.rows[i];
		if (r->info.values_src != CFG_VALUES_UPLOADERS) continue;
		clear_choices(r);
		set_fill_choices(st, r);
	}
	char **names = NULL;
	size_t n = 0;
	if (sxcu_dir_list(&names, &n) != 0) return;
	set_sync_list(st, st->uploads_page, &UPLOADER_LIST, names, n);
	grabit_strv_free(names, n);
}

static void describe_unknown(struct settings_state *st, struct set_row *r, const char *name) {
	const char *v = config_get(&st->cfg, name);
	const char *val = v ? v : "";
	const char *hint = config_suggest_key(name);
	r->alt[0].label = hint ? "Rename" : NULL;
	if (hint)
		grabit_xasprintf(&r->owned_hint, "set to %s, but grabit has no such key; did you mean %s?",
						 val, hint);
	else
		grabit_xasprintf(&r->owned_hint, "set to %s, but grabit has no such key, so it does nothing",
						 val);
}

static const struct set_list UNKNOWN_LIST = {
	.action = set_remove_unknown_ask,
	.alt = {set_rename_unknown},
	.prefix = "",
	.suffix = "",
	.section = "Unknown keys in config.toml",
	.button = "Remove",
	.unreadable = "grabit has no such key",
	.describe = describe_unknown,
};

static void refresh_unknown(struct settings_state *st) {
	char **names = calloc(st->cfg.n + 1, sizeof *names);
	size_t n = 0;
	if (!names) return;
	for (size_t i = 0; i < st->cfg.n; i++) {
		if (config_key_known(st->cfg.kvs[i].key)) continue;
		names[n] = strdup(st->cfg.kvs[i].key);
		if (names[n]) n++;
	}
	if (n > 1) qsort(names, n, sizeof *names, grabit_cmp_str);
	set_sync_list(st, 0, &UNKNOWN_LIST, names, n);
	grabit_strv_free(names, n);
}

static void add_note(struct settings_state *st, const char *key, const char *text) {
	struct set_row *r = set_find_row(st, key);
	if (!r) return;
	if (r->note[0])
		r->note_more++;
	else
		snprintf(r->note, sizeof r->note, "%s", text);
}

static const char *label_of(struct settings_state *st, const char *key) {
	struct set_row *r = set_find_row(st, key);
	return r ? r->label : key;
}

static bool kwin_offered(void) {
	static int known = -1;
	if (known < 0) known = grabit_desktop_is("KDE") && grabit_kwin_screenshot_available();
	return known;
}

static void backend_note(struct settings_state *st) {
	if (!st->wls) return;
	static const char *const NAMES[] = {"wlr", "ext", "kwin"};
	bool have[] = {st->wls->screencopy_manager != NULL,
				   st->wls->ext_copy_manager && st->wls->ext_source_manager, kwin_offered()};
	char list[32] = "";
	size_t off = 0;
	for (size_t i = 0; i < 3; i++)
		if (have[i]) grabit_join_appendf(list, sizeof list, &off, ", ", "%s", NAMES[i]);
	const char *want = config_get(&st->cfg, "capture.backend");
	char text[160];
	for (size_t i = 0; want && i < 3; i++)
		if (strcmp(want, NAMES[i]) == 0 && !have[i]) {
			snprintf(text, sizeof text, "This compositor does not offer %s; captures will fail%s%s",
					 want, list[0] ? ". It offers " : "", list);
			add_note(st, "capture.backend", text);
			return;
		}
	if (!list[0]) add_note(st, "capture.backend", "This compositor offers no capture protocol grabit can use");
}

static void set_refresh_notes(struct settings_state *st) {
	for (size_t i = 0; i < st->all.n; i++) {
		st->all.rows[i]->note[0] = '\0';
		st->all.rows[i]->note_more = 0;
	}
	backend_note(st);
	struct region_keybind_clash c[64];
	size_t n = region_keymap_clashes(&st->cfg, c, 64);
	for (size_t i = 0; i < n; i++) {
		const char *la = label_of(st, c[i].a), *lb = label_of(st, c[i].b);
		char ta[160], tb[160];
		if (c[i].taken) {
			snprintf(ta, sizeof ta, "Takes %s from %s", c[i].bind, lb);
			snprintf(tb, sizeof tb, "%s taken by %s", c[i].bind, la);
		} else {
			snprintf(ta, sizeof ta, "Also used by %s (%s)", lb, c[i].bind);
			snprintf(tb, sizeof tb, "Also used by %s (%s)", la, c[i].bind);
		}
		add_note(st, c[i].a, ta);
		add_note(st, c[i].b, tb);
	}
	for (size_t i = 0; i < st->all.n; i++) {
		struct set_row *r = st->all.rows[i];
		size_t len = strlen(r->note);
		if (r->note_more && len < sizeof r->note)
			snprintf(r->note + len, sizeof r->note - len, " and %zu more", r->note_more);
	}
}

void set_refresh_cfg(struct settings_state *st) {
	refresh_unknown(st);
	set_refresh_notes(st);
}

void settings_free_rows(struct settings_state *st) {
	for (size_t i = 0; i < st->all.n; i++)
		free_row(st->all.rows[i]);
	free(st->all.rows);
	for (size_t i = 0; i < st->n_pages; i++)
		free(st->pages[i].rows);
	free(st->results.rows);
	st->all = (struct set_page){0};
	st->n_pages = 0;
	st->results.rows = NULL;
}
