// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "history/history.h"
#include "history/internal.h"

#include "config/config.h"
#include "upload/upload.h"
#include "util/log.h"
#include "util/util.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static bool history_enabled(struct config *cfg, enum history_kind kind) {
	const char *on = config_get(cfg, "history.enabled");
	if (on && strcmp(on, "false") == 0) return false;
	if (kind != HISTORY_OCR) return true;
	const char *ocr = config_get(cfg, "history.ocr");
	return !ocr || strcmp(ocr, "false") != 0;
}
static int history_add(struct config *cfg, struct history_entry *e) {
	if (!history_enabled(cfg, e->kind)) return 0;
	static unsigned counter;
	char id[64];
	if (!e->time) e->time = (int64_t)time(NULL);
	snprintf(id, sizeof id, "%lld-%d-%u", (long long)e->time, (int)getpid(), counter++);
	char *saved_id = e->id;
	if (!e->id) e->id = id;
	char *line = history_entry_json(e);
	e->id = saved_id;
	if (!line) return -1;
	int lock = hist_lock_open();
	int rc = -1;
	if (lock >= 0) {
		int fd = open(history_file(), O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
		if (fd >= 0) {
			struct grabit_buf b = {0};
			char last = '\n';
			off_t end = lseek(fd, 0, SEEK_END);
			if (end > 0 && pread(fd, &last, 1, end - 1) == 1 && last != '\n') grabit_buf_putc(&b, '\n');
			grabit_buf_puts(&b, line);
			grabit_buf_putc(&b, '\n');
			rc = b.data && grabit_write_all(fd, b.data, b.len) == 0 ? 0 : -1;
			grabit_buf_free(&b);
			close(fd);
		}
		if (rc != 0) log_warn("history: could not write %s: %s", history_file(), strerror(errno));
	}
	hist_lock_close(lock);
	free(line);
	return rc;
}
static char *absolute(const char *path) {
	char buf[PATH_MAX];
	return strdup(path && realpath(path, buf) ? buf : path ? path
														   : "");
}

void history_record_upload(struct config *cfg, const char *service, const char *kept_path,
						   bool external, bool video, const struct upload_result *r) {
	if (!history_enabled(cfg, HISTORY_UPLOAD) || !r->url) return;
	struct history_entry e = {
		.kind = HISTORY_UPLOAD,
		.video = video,
		.external = external && kept_path,
		.url = r->url,
		.service = (char *)service,
	};
	char *path = kept_path ? absolute(kept_path) : NULL;
	char *del = NULL;
	if (upload_delete_target(service, cfg, r, &del, &e.delete_auth) == 0) e.delete_url = del;
	e.path = path;
	history_add(cfg, &e);
	free(path);
	free(del);
}

void history_record_file(struct config *cfg, const char *path, bool video) {
	if (!path || !history_enabled(cfg, HISTORY_FILE)) return;
	char *abs = absolute(path);
	struct history_entry e = {.kind = HISTORY_FILE, .video = video, .path = abs};
	history_add(cfg, &e);
	free(abs);
}

void history_record_ocr(struct config *cfg, const char *text, const char *lang,
						const char *target) {
	if (!text || !text[0] || !history_enabled(cfg, HISTORY_OCR)) return;
	struct history_entry e = {
		.kind = HISTORY_OCR,
		.text = (char *)text,
		.lang = (char *)lang,
		.target = (char *)target,
	};
	history_add(cfg, &e);
}
