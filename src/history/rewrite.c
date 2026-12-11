// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "history/history.h"
#include "history/internal.h"

#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct filter_ctx {
	const char *id;
	unsigned kinds;
	struct grabit_buf keep;
	struct grabit_buf *taken;
	const char *replace;
	struct grabit_buf gone;
	size_t dropped;
	size_t at;
};

static void put_line(struct grabit_buf *b, const char *line) {
	grabit_buf_puts(b, line);
	grabit_buf_putc(b, '\n');
}

static void filter_line(char *line, void *ud) {
	struct filter_ctx *c = ud;
	struct history_entry e;
	bool drop = false;
	size_t at = c->at++;
	if (hist_entry_parse(line, &e)) {
		drop = c->id ? strcmp(e.id, c->id) == 0 : (e.kind & c->kinds) != 0;
		if (drop && !c->replace && !c->taken) put_line(&c->gone, e.id);
		hist_entry_free(&e);
	}
	if (!drop) {
		put_line(&c->keep, line);
		return;
	}
	c->dropped++;
	if (c->replace) {
		put_line(&c->keep, c->replace);
	} else if (c->taken) {
		char pos[32];
		snprintf(pos, sizeof pos, "%zu\t", at);
		grabit_buf_puts(c->taken, pos);
		put_line(c->taken, line);
	}
}

static int rewrite(struct filter_ctx *c) {
	int lock = hist_lock_open();
	if (lock < 0) return -1;
	hist_each_line(filter_line, c);
	int rc = 0;
	if (c->dropped) {
		rc = paths_atomic_write(history_file(), c->keep.data ? c->keep.data : "", c->keep.len);
		if (rc != 0) log_error("history: could not rewrite %s", history_file());
	}
	hist_lock_close(lock);
	char *save = NULL;
	for (char *id = rc == 0 && c->gone.data ? strtok_r(c->gone.data, "\n", &save) : NULL; id;
		 id = strtok_r(NULL, "\n", &save))
		hist_drop_thumbs(id);
	grabit_buf_free(&c->gone);
	grabit_buf_free(&c->keep);
	return rc;
}

int history_take(const char *id, unsigned kinds, char **taken) {
	struct grabit_buf out = {0};
	struct filter_ctx c = {.id = id, .kinds = kinds, .taken = taken ? &out : NULL};
	int rc = rewrite(&c);
	if (taken) *taken = rc == 0 && c.dropped ? out.data : NULL;
	if (!taken || rc != 0 || !c.dropped) grabit_buf_free(&out);
	return rc != 0 ? -1 : (int)c.dropped;
}

int history_update(const struct history_entry *e) {
	char *line = history_entry_json(e);
	if (!line) return -1;
	struct filter_ctx c = {.id = e->id, .replace = line};
	int rc = rewrite(&c);
	free(line);
	return rc != 0 ? -1 : c.dropped ? 0
									: 1;
}

int history_remove(const char *id) {
	int n = history_take(id, 0, NULL);
	return n < 0 ? -1 : n ? 0
						  : 1;
}

int history_clear(unsigned kinds) {
	return history_take(NULL, kinds, NULL);
}

struct lines {
	char **v;
	size_t n;
	size_t cap;
};

static bool push_line(struct lines *l, size_t at, const char *line) {
	if (l->n == l->cap) {
		size_t cap = l->cap ? l->cap * 2 : 64;
		char **v = realloc(l->v, cap * sizeof *v);
		if (!v) return false;
		l->v = v;
		l->cap = cap;
	}
	char *copy = strdup(line);
	if (!copy) return false;
	if (at > l->n) at = l->n;
	memmove(&l->v[at + 1], &l->v[at], (l->n - at) * sizeof *l->v);
	l->v[at] = copy;
	l->n++;
	return true;
}

static void collect(char *line, void *ud) {
	struct lines *l = ud;
	push_line(l, l->n, line);
}

int history_restore(const char *taken) {
	if (!taken || !taken[0]) return 0;
	int lock = hist_lock_open();
	if (lock < 0) return -1;
	struct lines l = {0};
	hist_each_line(collect, &l);
	char *copy = strdup(taken), *save = NULL;
	for (char *t = copy ? strtok_r(copy, "\n", &save) : NULL; t; t = strtok_r(NULL, "\n", &save)) {
		char *tab = strchr(t, '\t');
		if (!tab) continue;
		push_line(&l, strtoul(t, NULL, 10), tab + 1);
	}
	free(copy);
	struct grabit_buf out = {0};
	for (size_t i = 0; i < l.n; i++) {
		put_line(&out, l.v[i]);
		free(l.v[i]);
	}
	free(l.v);
	int rc = paths_atomic_write(history_file(), out.data ? out.data : "", out.len);
	grabit_buf_free(&out);
	hist_lock_close(lock);
	return rc;
}
