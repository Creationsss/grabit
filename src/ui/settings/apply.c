// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ui/settings/internal.h"

#include "ui/settings/uploaders.h"
#include "ui/window.h"
#include "upload/sxcu.h"
#include "util/log.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void toast_change(struct settings_state *st, const struct set_row *r, bool reset) {
	if (reset) {
		char def[96];
		set_default_text(r, def, sizeof def);
		if (r->info.secret)
			set_toast(st, "%s cleared", r->label);
		else
			set_toast(st, "%s reset to %s", r->label, def);
		return;
	}
	const char *v = set_effective(st, r);
	switch (r->info.kind) {
	case CFG_KIND_BOOL:
		set_toast(st, "%s turned %s", r->label, strcmp(v, "true") == 0 ? "on" : "off");
		return;
	case CFG_KIND_ENUM:
		set_toast(st, "%s set to %s", r->label, set_dd_label(r, set_dd_index_of(st, r)));
		return;
	case CFG_KIND_INT:
	case CFG_KIND_TEXT:
	case CFG_KIND_KEYBIND:
		if (r->info.secret)
			set_toast(st, "%s saved", r->label);
		else
			set_toast(st, "%s set to %.60s", r->label, v);
		return;
	}
}

static void free_change(struct set_change *c) {
	free(c->before);
	free(c->after);
	free(c->sxcu);
	*c = (struct set_change){0};
}

void set_history_free(struct settings_state *st) {
	for (size_t i = 0; i < st->history_n; i++)
		free_change(&st->history[i]);
	st->history_n = st->history_pos = 0;
}

static struct set_change *push_change(struct settings_state *st) {
	while (st->history_n > st->history_pos)
		free_change(&st->history[--st->history_n]);
	if (st->history_n == SET_HISTORY) {
		free_change(&st->history[0]);
		memmove(st->history, st->history + 1, (SET_HISTORY - 1) * sizeof *st->history);
		st->history_n--;
	}
	struct set_change *c = &st->history[st->history_n++];
	st->history_pos = st->history_n;
	return c;
}

static void undo_action(struct settings_state *st, const char *arg) {
	(void)arg;
	set_undo(st);
}

static void undo_toast(struct settings_state *st) {
	set_ask(st, "Undo", false, undo_action, NULL);
}

static bool row_failed(struct settings_state *st, struct set_row *r, const char *err,
					   const char *fallback) {
	if (!r->error[0]) snprintf(r->error, sizeof r->error, "%s", err[0] ? err : fallback);
	ui_window_damage(st->win);
	return false;
}

static bool write_value(struct settings_state *st, struct set_row *r, const char *value) {
	if (st->cfg.unparsed) {
		snprintf(r->error, sizeof r->error, "%s", st->banner);
		ui_window_damage(st->win);
		return false;
	}
	const char *cur = set_value(st, r);
	const char *same = cur ? cur : r->info.def;
	if (value ? same && strcmp(value, same) == 0 : !cur) {
		r->error[0] = '\0';
		return false;
	}
	char err[sizeof r->error];
	log_capture_errors(err, sizeof err);
	int rc = config_write_key(r->key, value);
	log_capture_errors(NULL, 0);
	if (rc != 0) return row_failed(st, r, err, "could not save this setting");
	r->error[0] = '\0';
	set_reload(st);
	toast_change(st, r, value == NULL);
	ui_window_damage(st->win);
	return true;
}

static bool write_recorded(struct settings_state *st, struct set_row *r, const char *value) {
	const char *cur = set_value(st, r);
	char *before = cur ? strdup(cur) : NULL;
	if (!write_value(st, r, value)) {
		free(before);
		return false;
	}
	*push_change(st) = (struct set_change){.row = r, .before = before, .after = value ? strdup(value) : NULL};
	return true;
}

void set_apply(struct settings_state *st, struct set_row *r, const char *value) {
	if (r->scratch) {
		set_scratch_write(st, r, value);
		return;
	}
	if (value && !value[0]) value = NULL;
	if (r->submit) {
		r->error[0] = '\0';
		if (value) r->submit(st, value);
		return;
	}
	set_reload_stale(st);
	if (write_recorded(st, r, value)) undo_toast(st);
}

static const char *sxcu_what(const struct set_change *c) {
	if (!c->after) return "Uploader removed";
	return c->before ? "Uploader replaced" : "Uploader added";
}

static bool restore_sxcu(struct settings_state *st, struct set_change *c, const char *content) {
	char err[sizeof c->row->error];
	c->row->error[0] = '\0';
	log_capture_errors(err, sizeof err);
	int rc = content ? sxcu_dir_write(c->sxcu, content, strlen(content))
					 : sxcu_dir_remove(c->sxcu);
	log_capture_errors(NULL, 0);
	set_refresh_uploaders(st);
	if (rc != 0) return row_failed(st, c->row, err, "could not restore the uploader");
	set_toast(st, "%s", sxcu_what(c));
	return true;
}

bool set_add_sxcu(struct settings_state *st, const char *path_or_uri) {
	struct set_row *r = set_sxcu_row(st);
	if (!r) return false;
	char *path = set_resolve_path(path_or_uri);
	char err[sizeof r->error];
	char *name = NULL, *before = NULL, *after = NULL;
	size_t len = 0, old_len;
	log_capture_errors(err, sizeof err);
	int rc = -1;
	if (path && sxcu_dir_name(path, &name) == 0 &&
		grabit_read_file(path, SXCU_FILE_MAX, &after, &len) == 0) {
		sxcu_dir_read(name, &before, &old_len);
		rc = sxcu_dir_write(name, after, len);
	}
	log_capture_errors(NULL, 0);
	free(path);
	if (rc != 0) {
		free(name);
		free(before);
		free(after);
		return row_failed(st, r, err, "could not add this uploader");
	}
	struct set_change *c = push_change(st);
	*c = (struct set_change){.row = r, .before = before, .after = after, .sxcu = name};
	set_refresh_uploaders(st);
	set_toast(st, "%s", sxcu_what(c));
	undo_toast(st);
	return true;
}

static void remove_uploader(struct settings_state *st, const char *name) {
	struct set_row *add = set_sxcu_row(st);
	char *copy = strdup(name), *before = NULL;
	size_t len = 0;
	char err[sizeof add->error];
	log_capture_errors(err, sizeof err);
	int rc = copy && sxcu_dir_read(name, &before, &len) == 0 ? sxcu_dir_remove(name) : -1;
	log_capture_errors(NULL, 0);
	if (rc != 0 || !add) {
		free(copy);
		free(before);
		set_toast(st, "%s", err[0] ? err : "could not remove this uploader");
		return;
	}
	*push_change(st) = (struct set_change){.row = add, .before = before, .sxcu = copy};
	set_refresh_uploaders(st);
	set_toast(st, "Uploader %s removed", name);
	undo_toast(st);
}

void set_remove_uploader_ask(struct settings_state *st, struct set_row *r) {
	char *name = strndup(r->key, strlen(r->key) - strlen(".sxcu"));
	if (!name) return;
	const char *svc = config_get(&st->cfg, "service");
	bool in_use = svc && strcmp(svc, name) == 0;
	set_toast(st, "Remove uploader %s?%s", name, in_use ? " It is the current upload service" : "");
	set_ask(st, "Remove", true, remove_uploader, name);
}

static void replay(struct settings_state *st, bool undo) {
	if (undo ? st->history_pos == 0 : st->history_pos == st->history_n) {
		set_toast(st, undo ? "Nothing to undo" : "Nothing to redo");
		return;
	}
	set_reload_stale(st);
	size_t steps = 0;
	bool ok = false;
	for (;;) {
		size_t at = undo ? st->history_pos - 1 : st->history_pos;
		struct set_change *c = &st->history[at];
		bool more = undo ? c->chain && at > 0 : at + 1 < st->history_n && st->history[at + 1].chain;
		const char *content = undo ? c->before : c->after;
		ok = c->sxcu ? restore_sxcu(st, c, content) : write_value(st, c->row, content);
		if (!ok && c->row->error[0]) break;
		st->history_pos = undo ? at : at + 1;
		steps++;
		if (!more) break;
	}
	if (steps > 1) {
		set_toast(st, "%s: reset of %zu settings", undo ? "Undone" : "Redone", steps);
		return;
	}
	if (!ok) return;
	char msg[sizeof st->toast + 16];
	snprintf(msg, sizeof msg, "%s: %s", undo ? "Undone" : "Redone", st->toast);
	set_toast(st, "%s", msg);
}

void set_undo(struct settings_state *st) {
	replay(st, true);
}

void set_redo(struct settings_state *st) {
	replay(st, false);
}

static bool page_resettable(struct settings_state *st, const struct set_row *r) {
	return (r->scratch || !r->info.secret) && !r->submit && set_can_reset(st, r);
}

size_t set_page_resettable(struct settings_state *st, const struct set_page *p) {
	size_t n = 0;
	for (size_t i = 0; i < p->n; i++)
		n += page_resettable(st, p->rows[i]);
	return n;
}

static void reset_page(struct settings_state *st, const char *title) {
	struct set_page *p = NULL;
	for (size_t i = 0; i < st->n_pages && !p; i++)
		if (strcmp(st->pages[i].title, title) == 0) p = &st->pages[i];
	if (!p) return;
	set_reload_stale(st);
	size_t done = 0, cleared = 0;
	for (size_t i = 0; i < p->n; i++) {
		struct set_row *r = p->rows[i];
		if (!page_resettable(st, r)) continue;
		if (r->scratch) {
			set_scratch_write(st, r, NULL);
			cleared++;
			continue;
		}
		if (!write_recorded(st, r, NULL)) {
			if (r->error[0]) break;
			continue;
		}
		st->history[st->history_n - 1].chain = done > 0;
		done++;
	}
	if (done == 1) {
		undo_toast(st);
	} else if (done > 1) {
		set_toast(st, "Reset %zu settings on %s", done, p->title);
		undo_toast(st);
	} else if (cleared) {
		set_toast(st, "Back to your settings for the next upload");
	}
}

void set_reset_page_ask(struct settings_state *st) {
	if (st->page >= st->n_pages) return;
	struct set_page *p = &st->pages[st->page];
	size_t n = set_page_resettable(st, p);
	if (!n) return;
	set_toast(st, "Reset %zu setting%s on %s?", n, n == 1 ? "" : "s", p->title);
	set_ask(st, "Reset", true, reset_page, strdup(p->title));
}
