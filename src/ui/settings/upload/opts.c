// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "ui/window.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define QUEUE_KEY "grabit -f <file>"
#define ORIGINAL_NAME "x-zipline-original-name"
#define FILENAME "x-zipline-filename"

static const char *const EXPIRY[] = {"never", "5min", "10min", "15min", "30min", "1h", "2h",
									 "3h", "4h", "5h", "6h", "8h", "12h", "1d", "3d", "5d", "7d",
									 "1w", "1.5w", "2w", "3w", "30d", "45.625d", "60d", "90d",
									 "120d", "0.5 year", "1y", NULL};
static const char *const EXPIRY_LABELS[] = {
	"Never", "5 minutes", "10 minutes", "15 minutes", "30 minutes", "1 hour", "2 hours",
	"3 hours", "4 hours", "5 hours", "6 hours", "8 hours", "12 hours", "1 day", "3 days",
	"5 days", "7 days", "1 week", "1.5 weeks", "2 weeks", "3 weeks", "1 month (30 days)",
	"1.5 months (~45 days)", "2 months (60 days)", "3 months (90 days)", "4 months (120 days)",
	"6 months (0.5 year)", "1 year", NULL};
static const char *const FORMATS[] = {"random", "date", "uuid", "name", "gfycat", NULL};
static const char *const FORMAT_LABELS[] = {"Random", "Date", "UUID", "Use file name",
											"Gfycat-style name", NULL};
static const char *const COMPRESS[] = {"jpg", "png", "webp", "jxl", NULL};
static const char *const COMPRESS_LABELS[] = {".jpg", ".png", ".webp", ".jxl", NULL};

static const struct set_dep ONLY_ZIPLINE = {NULL, UPQ_SERVICE_KEY, "zipline",
											"Only used for zipline uploads"};
static const struct set_dep ONLY_NEST = {NULL, UPQ_SERVICE_KEY, "nest", "Only used for nest uploads"};

struct once_def {
	const char *cfg;
	const char *label;
	const char *hint;
	const char *section;
	const char *example;
	const char *const *choices;
	const char *const *labels;
	const char *empty;
};

#define ZL(h) "services.zipline.headers.x-zipline-" h

static const struct once_def ONCE[] = {
	{ZL("deletes-at"), "Deletes at", "the files delete themselves after this long", "Zipline", NULL, EXPIRY, EXPIRY_LABELS, "Server default"},
	{ZL("format"), "Name format",
	 "the link name to use; Override file name wins for a single file", "Zipline",
	 NULL, FORMATS, FORMAT_LABELS, "Use file name (grabit default)"},
	{ZL("image-compression-type"), "Compression format",
	 "the format images are compressed to, only when a compression percent is set", "Zipline", NULL, COMPRESS, COMPRESS_LABELS, "Server default"},
	{ZL("image-compression-percent"), "Compression",
	 "0-100, the compression level for images only; empty turns it off", "Zipline",
	 "optional", NULL, NULL, NULL},
	{ZL("max-views"), "Max views",
	 "the files are deleted after this many views; empty allows any number", "Zipline", "optional", NULL, NULL, NULL},
	{ZL("folder"), "Add to a folder", "id of a zipline folder for the files", "Zipline", "optional", NULL, NULL, NULL},
	{ZL("domain"), "Override domain", "return links on this domain instead", "Zipline", "files.example.com", NULL, NULL, NULL},
	{ZL("filename"), "Override file name",
	 "use this name instead of Name format; ignored when uploading more than one file", "Zipline", "optional", NULL, NULL, NULL},
	{ZL("password"), "Password", "viewers have to enter it to see the files", "Zipline", "optional", NULL, NULL, NULL},
	{ZL("original-name"), "Add original name",
	 "downloads keep the file's own name; the link still follows Name format", "Zipline", NULL, NULL, NULL, NULL},
	{"services.zipline.chunked", "Chunked upload", "split each file into chunks, for big files",
	 "Zipline", NULL, NULL, NULL, NULL},
	{"services.nest.folder", "Folder", "optional folder uuid", "Nest", NULL, NULL, NULL,
	 NULL},
	{"history.enabled", "Add to history", "show the uploads on the History tab", "After uploading", NULL, NULL, NULL, NULL},
	{"notifications", "Notification", "a desktop notification for each finished upload",
	 "After uploading", NULL, NULL, NULL, NULL},
};

static bool is_flag_row(const struct set_row *r) {
	return r->once && strstr(r->once, ORIGINAL_NAME) != NULL;
}

static struct set_row *scratch_row(struct settings_state *st, const char *key, const char *cfg,
								   const char *label, const char *hint) {
	struct set_row *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	r->key = key;
	r->once = cfg;
	r->scratch = true;
	r->hint = hint;
	snprintf(r->label, sizeof r->label, "%s", label);
	if (config_key_info(cfg, &r->info) != 0) {
		free(r);
		return NULL;
	}
	set_fill_choices(st, r);
	if (r->info.secret) r->aux = AUX_EYE;
	if (set_page_push(&st->all, r) != 0) {
		free(r);
		return NULL;
	}
	return r;
}

static struct set_row *option_row(struct settings_state *st, const struct once_def *d) {
	struct set_row *r = scratch_row(st, NULL, d->cfg, d->label, d->hint);
	if (!r) return NULL;
	grabit_xasprintf(&r->owned_key, "upload once %s", d->cfg);
	r->key = r->owned_key;
	r->section = d->section;
	r->dep = strcmp(d->section, "Zipline") == 0 ? &ONLY_ZIPLINE
			 : strcmp(d->section, "Nest") == 0	? &ONLY_NEST
												: NULL;
	if (d->example) r->info.example = d->example;
	if (d->choices) {
		r->info.kind = CFG_KIND_ENUM;
		r->info.allow_empty = true;
		r->info.open_values = true;
		r->empty_label = d->empty;
		for (size_t k = 0; d->choices[k]; k++)
			set_push_choice(r, d->choices[k]);
		r->choice_labels = d->labels;
	}
	if (is_flag_row(r)) {
		r->info.kind = CFG_KIND_BOOL;
		r->info.def = "false";
	}
	return r;
}

int set_add_upload_rows(struct settings_state *st, struct set_page *p) {
	struct set_upq *q = calloc(1, sizeof *q);
	if (!q) return -1;
	st->upq = q;
	q->out_fd = q->prog_fd = -1;
	q->pop = SET_NONE;
	q->shown = UPQ_SHOWN;
	size_t n = 1 + sizeof ONCE / sizeof *ONCE;
	q->opts = calloc(n, sizeof *q->opts);
	if (!q->opts) return -1;
	struct set_row *row = set_extra_row(st, p, QUEUE_KEY, "Files", NULL);
	if (!row) return -1;
	row->custom = &SET_UPQ_CUSTOM;
	struct set_row *s = scratch_row(st, UPQ_SERVICE_KEY, "service", "Service",
									"where these files go; the Uploads page sets the default");
	if (!s) return -1;
	s->section = "Upload options";
	s->page = p->title;
	q->opts[q->n_opts++] = s;
	for (size_t i = 0; i < sizeof ONCE / sizeof *ONCE; i++) {
		struct set_row *r = option_row(st, &ONCE[i]);
		if (!r) return -1;
		r->page = p->title;
		q->opts[q->n_opts++] = r;
	}
	return 0;
}

void upq_set_options(struct settings_state *st, bool open) {
	struct set_upq *q = st->upq;
	struct set_page *p = &st->pages[st->upload_page];
	q->options_open = open;
	p->n = 1;
	for (size_t i = 0; open && i < q->n_opts; i++)
		set_page_push(p, q->opts[i]);
	if (st->focus >= p->n) st->focus = 0;
	ui_window_damage(st->win);
}

size_t upq_changes(const struct set_upq *q) {
	size_t n = 0;
	for (size_t i = 0; i < q->n_opts; i++)
		n += q->opts[i]->once_value != NULL;
	return n;
}

const char *set_scratch_value(struct settings_state *st, const struct set_row *r) {
	if (r->once_value) return r->once_value;
	const char *v = config_get(&st->cfg, r->once);
	if (is_flag_row(r)) return v && strcmp(v, "true") == 0 ? "true" : "false";
	return v;
}

void set_scratch_write(struct settings_state *st, struct set_row *r, const char *value) {
	r->error[0] = '\0';
	if (is_flag_row(r) && value) value = strcmp(value, "true") == 0 ? "true" : "";
	if (value && value[0]) {
		struct config probe = {0};
		char err[sizeof r->error];
		log_capture_errors(err, sizeof err);
		int rc = config_set(&probe, r->once, value);
		log_capture_errors(NULL, 0);
		config_free(&probe);
		if (rc != 0) {
			snprintf(r->error, sizeof r->error, "%s", err[0] ? err : "this value is not valid");
			ui_window_damage(st->win);
			return;
		}
	}
	const char *mine = config_get(&st->cfg, r->once);
	const char *eff = mine ? mine : is_flag_row(r) ? ""
								: r->info.def	   ? r->info.def
												   : "";
	free(r->once_value);
	r->once_value = !value || strcmp(value, eff) == 0 ? NULL : strdup(value);
	if (r->once_value && is_flag_row(r) && !r->once_value[0]) {
		free(r->once_value);
		r->once_value = strdup("false");
	}
	ui_window_damage(st->win);
}

char *set_upload_overlay(const struct set_upq *q, size_t files) {
	struct config ov = {0};
	for (size_t i = 0; i < q->n_opts; i++) {
		const struct set_row *r = q->opts[i];
		if (!r->once_value || strcmp(r->once, "service") == 0) continue;
		if (files > 1 && strstr(r->once, FILENAME)) continue;
		const char *v = is_flag_row(r) && strcmp(r->once_value, "true") != 0 ? "" : r->once_value;
		if (config_set(&ov, r->once, v) != 0) {
			config_free(&ov);
			return NULL;
		}
	}
	if (ov.n == 0) {
		config_free(&ov);
		return strdup("");
	}
	char name[64];
	snprintf(name, sizeof name, "upload-%d.toml", (int)getpid());
	char *path = paths_temp_file(name);
	if (path && config_write_to(&ov, path) != 0) {
		free(path);
		path = NULL;
	}
	config_free(&ov);
	return path;
}
