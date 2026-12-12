// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "history/history.h"
#include "history/internal.h"

#include "config/config.h"
#include "upload/upload.h"
#include "util/json_path.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

#include <json-c/json.h>

static const char *const KIND_NAMES[] = {
	[HISTORY_UPLOAD] = "upload",
	[HISTORY_FILE] = "file",
	[HISTORY_OCR] = "ocr",
};

static const char *history_kind_name(enum history_kind kind) {
	return kind == HISTORY_UPLOAD || kind == HISTORY_FILE || kind == HISTORY_OCR
			   ? KIND_NAMES[kind]
			   : "?";
}

static enum history_kind kind_from(const char *s) {
	for (enum history_kind k = HISTORY_UPLOAD; k <= HISTORY_OCR; k <<= 1)
		if (s && strcmp(s, KIND_NAMES[k]) == 0) return k;
	return 0;
}

const char *history_file(void) {
	static char path[PATH_MAX];
	snprintf(path, sizeof path, "%s/history.jsonl", paths_state_dir());
	return path;
}

static char g_thumb_dir[PATH_MAX];

static void find_thumb_dir(void) {
	const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
	if (xdg && xdg[0] == '/')
		snprintf(g_thumb_dir, sizeof g_thumb_dir, "%s/grabit/history", xdg);
	else
		snprintf(g_thumb_dir, sizeof g_thumb_dir, "%s/.cache/grabit/history", home ? home : "");
}

const char *history_thumb_dir(void) {
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	pthread_once(&once, find_thumb_dir);
	return g_thumb_dir;
}

static bool valid_id(const char *id) {
	if (!id || !id[0] || id[0] == '.') return false;
	for (const char *p = id; *p; p++)
		if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return false;
	return strlen(id) < 128;
}

void history_thumb_path(const char *id, const char *ext, char *out, size_t n) {
	int w = valid_id(id) ? snprintf(out, n, "%s/%s%s", history_thumb_dir(), id, ext) : -1;
	if (n && (w < 0 || (size_t)w >= n)) out[0] = '\0';
}

void hist_drop_thumbs(const char *id) {
	static const char *const EXTS[] = {".png", ".none", ".orig", ".meta", ".part", ".orig.part"};
	char path[PATH_MAX];
	for (size_t i = 0; i < sizeof EXTS / sizeof *EXTS; i++) {
		history_thumb_path(id, EXTS[i], path, sizeof path);
		if (path[0]) unlink(path);
	}
}

int64_t history_stamp(void) {
	return grabit_file_mtime_ns(history_file());
}

int hist_lock_open(void) {
	if (paths_mkdir_p(paths_state_dir(), 0755) != 0) return -1;
	char path[PATH_MAX];
	snprintf(path, sizeof path, "%s/history.lock", paths_state_dir());
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0) {
		log_error("history: cannot open %s: %s", path, strerror(errno));
		return -1;
	}
	while (flock(fd, LOCK_EX) != 0)
		if (errno != EINTR) {
			close(fd);
			return -1;
		}
	return fd;
}

void hist_lock_close(int fd) {
	if (fd < 0) return;
	flock(fd, LOCK_UN);
	close(fd);
}

static void put_str(struct json_object *o, const char *key, const char *val) {
	if (val && val[0]) json_object_object_add(o, key, json_object_new_string(val));
}

char *history_entry_json(const struct history_entry *e) {
	struct json_object *o = json_object_new_object();
	if (!o) return NULL;
	put_str(o, "id", e->id);
	json_object_object_add(o, "time", json_object_new_int64(e->time));
	put_str(o, "kind", history_kind_name(e->kind));
	if (e->video) json_object_object_add(o, "video", json_object_new_boolean(1));
	put_str(o, "path", e->path);
	put_str(o, "url", e->url);
	put_str(o, "service", e->service);
	put_str(o, "delete_url", e->delete_url);
	if (e->delete_auth) json_object_object_add(o, "delete_auth", json_object_new_boolean(1));
	if (e->external) json_object_object_add(o, "external", json_object_new_boolean(1));
	put_str(o, "text", e->text);
	put_str(o, "lang", e->lang);
	put_str(o, "target", e->target);
	const char *s = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
	char *out = s ? strdup(s) : NULL;
	json_object_put(o);
	return out;
}

void hist_entry_free(struct history_entry *e) {
	free(e->id);
	free(e->path);
	free(e->url);
	free(e->service);
	free(e->delete_url);
	free(e->text);
	free(e->lang);
	free(e->target);
	*e = (struct history_entry){0};
}

bool hist_entry_parse(const char *line, struct history_entry *e) {
	*e = (struct history_entry){0};
	struct json_object *o = json_tokener_parse(line);
	if (!o) return false;
	char *kind = grabit_json_get_string(o, "kind");
	e->kind = kind_from(kind);
	free(kind);
	e->id = grabit_json_get_string(o, "id");
	struct json_object *t = NULL;
	if (json_object_object_get_ex(o, "time", &t)) e->time = json_object_get_int64(t);
	e->video = grabit_json_get_bool(o, "video");
	e->delete_auth = grabit_json_get_bool(o, "delete_auth");
	e->external = grabit_json_get_bool(o, "external");
	e->path = grabit_json_get_string(o, "path");
	e->url = grabit_json_get_string(o, "url");
	e->service = grabit_json_get_string(o, "service");
	e->delete_url = grabit_json_get_string(o, "delete_url");
	e->text = grabit_json_get_string(o, "text");
	e->lang = grabit_json_get_string(o, "lang");
	e->target = grabit_json_get_string(o, "target");
	json_object_put(o);
	if (e->kind && valid_id(e->id)) return true;
	hist_entry_free(e);
	return false;
}

void hist_each_line(void (*fn)(char *line, void *ud), void *ud) {
	FILE *f = fopen(history_file(), "re");
	if (!f) return;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	while ((n = getline(&line, &cap, f)) > 0) {
		while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
			line[--n] = '\0';
		if (n > 0) fn(line, ud);
	}
	free(line);
	fclose(f);
}

struct load_ctx {
	unsigned kinds;
	struct history_list *out;
	size_t cap;
	bool oom;
};

static void load_line(char *line, void *ud) {
	struct load_ctx *c = ud;
	struct history_entry e;
	if (c->oom || !hist_entry_parse(line, &e)) return;
	if (!(e.kind & c->kinds)) {
		hist_entry_free(&e);
		return;
	}
	if (c->out->n == c->cap) {
		size_t cap = c->cap ? c->cap * 2 : 64;
		struct history_entry *v = realloc(c->out->v, cap * sizeof *v);
		if (!v) {
			c->oom = true;
			hist_entry_free(&e);
			return;
		}
		c->out->v = v;
		c->cap = cap;
	}
	c->out->v[c->out->n++] = e;
}

int history_load(unsigned kinds, struct history_list *out) {
	*out = (struct history_list){0};
	struct load_ctx c = {.kinds = kinds, .out = out};
	hist_each_line(load_line, &c);
	if (c.oom) {
		history_list_free(out);
		return -1;
	}
	for (size_t i = 0; i < out->n / 2; i++) {
		struct history_entry t = out->v[i];
		out->v[i] = out->v[out->n - 1 - i];
		out->v[out->n - 1 - i] = t;
	}
	return 0;
}

void history_list_free(struct history_list *l) {
	for (size_t i = 0; i < l->n; i++)
		hist_entry_free(&l->v[i]);
	free(l->v);
	*l = (struct history_list){0};
}

const struct history_entry *history_find(const struct history_list *l, const char *ref) {
	if (!ref || !ref[0]) return NULL;
	for (size_t i = 0; i < l->n; i++)
		if (strcmp(l->v[i].id, ref) == 0) return &l->v[i];
	bool digits = true;
	for (const char *p = ref; *p && digits; p++)
		digits = isdigit((unsigned char)*p);
	if (!digits) return NULL;
	long n = strtol(ref, NULL, 10);
	return n >= 1 && (size_t)n <= l->n ? &l->v[n - 1] : NULL;
}

bool history_can_delete_host(const struct history_entry *e) {
	return e->kind == HISTORY_UPLOAD && e->delete_url && e->delete_url[0];
}

bool history_has_file(const struct history_entry *e) {
	return e->kind != HISTORY_OCR && e->path && access(e->path, F_OK) == 0;
}

bool history_can_delete_file(const struct history_entry *e) {
	return !e->external && history_has_file(e);
}

bool history_host_keeps(const struct history_entry *e) {
	return e->kind == HISTORY_UPLOAD && !history_can_delete_host(e);
}

void history_delete_summary(const struct history_entry *e, unsigned what, char *out, size_t n) {
	const char *parts[3];
	char host[160], file[PATH_MAX + 16];
	size_t k = 0;
	if ((what & HISTORY_DELETE_HOST) && history_can_delete_host(e)) {
		snprintf(host, sizeof host, "delete it from %s", e->service ? e->service : "the host");
		parts[k++] = host;
	}
	if ((what & HISTORY_DELETE_FILE) && history_can_delete_file(e)) {
		char shown[PATH_MAX];
		grabit_tilde_path(e->path, shown, sizeof shown);
		snprintf(file, sizeof file, "delete %s", shown);
		parts[k++] = file;
	}
	parts[k] = k ? "forget it" : "forget this entry";
	k++;
	struct grabit_buf b = {0};
	for (size_t i = 0; i < k; i++) {
		if (i) grabit_buf_puts(&b, i + 1 == k ? " and " : ", ");
		grabit_buf_puts(&b, parts[i]);
	}
	snprintf(out, n, "%s", b.data ? b.data : "");
	grabit_buf_free(&b);
}
