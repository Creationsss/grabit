// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "upload/upload.h"

#include "util/log.h"
#include "util/util.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>

#include "version.h"

static size_t buf_write(char *ptr, size_t size, size_t nmemb, void *user) {
	struct grabit_buf *b = user;
	size_t total = size * nmemb;
	return grabit_buf_putn(b, ptr, total) == 0 ? total : 0;
}

static bool g_progress_shown;
static curl_off_t g_progress_bytes = -1;
static int64_t g_progress_ms;

static long long g_span_base;
static long long g_span_total;

void upload_progress_span(long long base, long long total) {
	g_span_base = base;
	g_span_total = total;
}

static int g_report_fd = -2;

static int progress_fd(void) {
	if (g_report_fd != -2) return g_report_fd;
	g_report_fd = -1;
	const char *env = getenv("GRABIT_PROGRESS_FD");
	char *end = NULL;
	long n = env && env[0] ? strtol(env, &end, 10) : -1;
	struct stat sb;
	if (end && !*end && n > 2 && n < 1024 && fstat((int)n, &sb) == 0 && S_ISFIFO(sb.st_mode)) {
		g_report_fd = (int)n;
		signal(SIGPIPE, SIG_IGN);
	}
	unsetenv("GRABIT_PROGRESS_FD");
	return g_report_fd;
}

static void report_progress(curl_off_t ulnow, curl_off_t ultotal) {
	static int64_t last_ms;
	static long long last_sent = -1;
	int fd = progress_fd();
	if (fd < 0 || ultotal <= 0) return;
	long long sent = g_span_base + (long long)ulnow;
	long long total = g_span_total > 0 ? g_span_total : (long long)ultotal;
	int64_t now = grabit_now_ms();
	if (sent == last_sent || (sent < total && now - last_ms < 100)) return;
	char line[64];
	int n = snprintf(line, sizeof line, "%lld %lld\n", sent, total);
	if (write(fd, line, (size_t)n) < 0 && errno != EAGAIN) {
		close(fd);
		g_report_fd = -1;
		return;
	}
	last_ms = now;
	last_sent = sent;
}

static int upload_xfer_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
						  curl_off_t ultotal, curl_off_t ulnow) {
	(void)clientp;
	(void)dltotal;
	(void)dlnow;
	report_progress(ulnow, ultotal);
	if (ultotal <= 0 || log_is_silent() || !isatty(STDERR_FILENO)) return 0;

	int64_t now = grabit_now_ms();
	bool done = ulnow >= ultotal;
	if (ulnow == g_progress_bytes) return 0;
	if (!done && g_progress_ms && now - g_progress_ms < 100) return 0;
	g_progress_ms = now;
	g_progress_bytes = ulnow;

	double mib = 1024.0 * 1024.0;
	fprintf(stderr, "\r  uploading %3.0f%% (%.1f/%.1f MiB)",
			(double)ulnow * 100.0 / (double)ultotal, (double)ulnow / mib,
			(double)ultotal / mib);
	fflush(stderr);
	g_progress_shown = true;
	return 0;
}

static void upload_progress_finish(void) {
	g_progress_bytes = -1;
	g_progress_ms = 0;
	if (!g_progress_shown) return;
	fputs("\r\033[K", stderr);
	fflush(stderr);
	g_progress_shown = false;
}

static void curl_common(CURL *curl) {
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, upload_xfer_cb);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 120L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "grabit/" GRABIT_VERSION);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS,
					 (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS,
					 (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
}

static size_t value_clean_len(const char *value) {
	size_t n = strlen(value);
	while (n > 0 && (value[n - 1] == '\r' || value[n - 1] == '\n' ||
					 value[n - 1] == ' ' || value[n - 1] == '\t'))
		n--;
	for (size_t i = 0; i < n; i++) {
		if (value[i] == '\r' || value[i] == '\n') return 0;
	}
	return n;
}

static bool header_name_ok(const char *name) {
	if (!name || !*name) return false;
	for (const char *p = name; *p; p++) {
		unsigned char c = (unsigned char)*p;
		if (c <= 0x20 || c == 0x7f || c == ':') return false;
	}
	return true;
}

struct curl_slist *upload_header_append(struct curl_slist *list, const char *name,
										const char *value, bool *oom) {
	static bool warned_name, warned_value;
	if (!header_name_ok(name)) {
		if (!warned_name) {
			warned_name = true;
			log_warn("upload: dropping header with invalid name `%s`", name ? name : "");
		}
		return list;
	}
	size_t vlen = value_clean_len(value);
	if (vlen == 0) {
		if (!warned_value) {
			warned_value = true;
			log_warn("upload: dropping header `%s` (empty or contains CR/LF)", name);
		}
		return list;
	}
	size_t n = strlen(name) + vlen + 3;
	char *line = malloc(n);
	if (!line) {
		*oom = true;
		return list;
	}
	snprintf(line, n, "%s: %.*s", name, (int)vlen, value);
	struct curl_slist *next = curl_slist_append(list, line);
	free(line);
	if (!next) *oom = true;
	return next ? next : list;
}

void upload_curl_setup(CURL *c, const char *url, struct curl_slist *hdrs, struct grabit_buf *resp) {
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, buf_write);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, resp);
	curl_common(c);
}

CURLcode upload_curl_perform(CURL *c, long *http) {
	CURLcode rc = curl_easy_perform(c);
	upload_progress_finish();
	*http = 0;
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, http);
	return rc;
}

CURLcode upload_post(CURL *c, const char *url, struct curl_slist *hdrs, const char *body, long timeout_s,
					 struct grabit_buf *resp, long *http) {
	upload_curl_setup(c, url, hdrs, resp);
	curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 1L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
	char safe[512];
	grabit_redact_url(url, safe, sizeof safe);
	log_debug("POST %s", safe);
	CURLcode rc = upload_curl_perform(c, http);
	if (resp->data) resp->data[resp->len] = '\0';
	return rc;
}
