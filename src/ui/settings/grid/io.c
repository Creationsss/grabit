// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/grid.h"

#include "util/paths.h"
#include "version.h"

#include <curl/curl.h>
#include <limits.h>
#include <stdio.h>
#include <strings.h>
#include <unistd.h>

#define FETCH_MAX (40L * 1024 * 1024)

struct fetch {
	FILE *f;
	long n;
	bool io;
	atomic_bool *stop;
};

static size_t fetch_write(char *p, size_t size, size_t nmemb, void *ud) {
	struct fetch *x = ud;
	size_t t = size * nmemb;
	if (x->n + (long)t > FETCH_MAX) return 0;
	x->n += (long)t;
	size_t w = fwrite(p, 1, t, x->f);
	if (w < t) x->io = true;
	return w;
}

static int fetch_progress(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
	(void)a;
	(void)b;
	(void)c;
	(void)d;
	return atomic_load(((struct fetch *)ud)->stop) ? 1 : 0;
}

static bool image_type(const char *ctype) {
	return ctype && (strncasecmp(ctype, "image/png", 9) == 0 ||
					 strncasecmp(ctype, "image/jpeg", 10) == 0 ||
					 strncasecmp(ctype, "image/webp", 10) == 0);
}

static void curl_init(void) {
	curl_global_init(CURL_GLOBAL_DEFAULT);
}

int grid_fetch(atomic_bool *stop, const char *url, const char *dest) {
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	pthread_once(&once, curl_init);
	CURL *curl = curl_easy_init();
	FILE *f = curl ? fopen(dest, "wbe") : NULL;
	if (!f) {
		if (curl) curl_easy_cleanup(curl);
		return -1;
	}
	struct fetch x = {.f = f, .stop = stop};
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fetch_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &x);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, fetch_progress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &x);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "grabit/" GRABIT_VERSION);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#endif
	CURLcode rc = curl_easy_perform(curl);
	long code = 0;
	char *ctype = NULL;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
	curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ctype);
	bool image = image_type(ctype);
	curl_easy_cleanup(curl);
	if (fclose(f) != 0) x.io = true;
	if (rc == CURLE_WRITE_ERROR || x.io) return x.io ? -1 : 1;
	if (rc != CURLE_OK) return -1;
	if (code >= 200 && code < 300) return image ? 0 : 1;
	return code >= 400 && code < 500 && code != 408 && code != 429 ? 1 : -1;
}

void grid_mark_none(const char *id) {
	char path[PATH_MAX];
	history_thumb_path(id, ".none", path, sizeof path);
	FILE *f = path[0] ? fopen(path, "we") : NULL;
	if (f) fclose(f);
}

void grid_temp_path(const char *base, char *out, size_t n) {
	static atomic_uint counter;
	snprintf(out, n, "%s.%d.%u.part", base, (int)getpid(), atomic_fetch_add(&counter, 1));
}

static atomic_int g_live;

void grid_thread_leave(void) {
	atomic_fetch_sub(&g_live, 1);
}

bool grid_spawn(void *(*fn)(void *), void *arg) {
	pthread_t th;
	atomic_fetch_add(&g_live, 1);
	if (pthread_create(&th, NULL, fn, arg) != 0) {
		grid_thread_leave();
		return false;
	}
	pthread_detach(th);
	return true;
}

void grid_threads_wait(int max_ms) {
	for (int waited = 0; atomic_load(&g_live) > 0 && waited < max_ms; waited += 5)
		usleep(5000);
}
