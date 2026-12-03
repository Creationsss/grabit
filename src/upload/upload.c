// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "upload/upload.h"

#include "config/config.h"
#include "log.h"
#include "notify/notify.h"
#include "upload/internal.h"
#include "upload/sxcu.h"
#include "upload/zipline.h"
#include "util/json_path.h"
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
#include <json-c/json.h>

#include "version.h"

size_t upload_curl_buf_write(char *ptr, size_t size, size_t nmemb, void *user) {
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

void upload_progress_finish(void) {
	g_progress_bytes = -1;
	g_progress_ms = 0;
	if (!g_progress_shown) return;
	fputs("\r\033[K", stderr);
	fflush(stderr);
	g_progress_shown = false;
}

void upload_curl_common(CURL *curl) {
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

static char *extract_url(struct json_object *root, const char *paths) {
	const char *p = paths;
	while (*p) {
		const char *bar = strchr(p, '|');
		size_t len = bar ? (size_t)(bar - p) : strlen(p);
		char one[256];
		if (len >= sizeof one) return NULL;
		memcpy(one, p, len);
		one[len] = '\0';
		char *got = grabit_json_path_string(root, one);
		if (got) return got;
		if (!bar) break;
		p = bar + 1;
	}
	return NULL;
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

const char *upload_missing_setting(struct config *cfg, const char *service) {
	const struct service *svc = gup_find_service(service);
	if (!svc) return NULL;
	if (!svc->url && !config_get(cfg, "services.zipline.domain")) return "services.zipline.domain";
	if (gup_lookup_auth(cfg, svc->name)) return NULL;
	static _Thread_local char key[64];
	snprintf(key, sizeof key, "services.%s.auth", svc->name);
	return key;
}

CURLcode upload_post(CURL *c, const char *url, struct curl_slist *hdrs, const char *body, long timeout_s,
					 struct grabit_buf *resp, long *http) {
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
	curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, upload_curl_buf_write);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, resp);
	upload_curl_common(c);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 1L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
	char safe[512];
	grabit_redact_url(url, safe, sizeof safe);
	log_debug("POST %s", safe);
	CURLcode rc = curl_easy_perform(c);
	*http = 0;
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, http);
	if (resp->data) resp->data[resp->len] = '\0';
	return rc;
}

static int send_delete(const char *url, const char *method, struct curl_slist *headers) {
	CURL *curl = curl_easy_init();
	if (!curl) return -1;
	struct grabit_buf body = {0};
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, upload_curl_buf_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
	upload_curl_common(curl);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);
	CURLcode rc = curl_easy_perform(curl);
	long http_code = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	curl_easy_cleanup(curl);
	grabit_buf_free(&body);
	if (rc != CURLE_OK) {
		log_error("%s", curl_easy_strerror(rc));
		return -1;
	}
	if (http_code < 200 || http_code >= 300) {
		log_error("the host answered HTTP %ld", http_code);
		return -1;
	}
	return 0;
}

int upload_delete_target(const char *service_name, struct config *cfg,
						 const struct upload_result *r, char **url, bool *needs_auth) {
	*url = NULL;
	*needs_auth = false;
	const struct service *svc = gup_find_service(service_name);
	if (!svc) {
		if (!r->del_url || !r->del_url[0]) return 1;
		*url = strdup(r->del_url);
		return *url ? 0 : -1;
	}
	if (strcmp(svc->name, "zipline") != 0) return 1;
	const char *domain = config_get(cfg, "services.zipline.domain");
	if (!domain) return -1;
	*url = zipline_delete_url(domain, r->body);
	*needs_auth = true;
	return *url ? 0 : 1;
}

int upload_delete_url(const char *service_name, struct config *cfg, const char *url,
					  bool needs_auth) {
	if (!needs_auth) return send_delete(url, "GET", NULL);
	const struct service *svc = gup_find_service(service_name);
	const char *auth = svc ? gup_resolve_auth(cfg, svc->name) : NULL;
	if (!auth) return -1;
	bool oom = false;
	struct curl_slist *headers = upload_header_append(NULL, svc->auth_name, auth, &oom);
	int rc = oom ? -1 : send_delete(url, "DELETE", headers);
	curl_slist_free_all(headers);
	return rc;
}

int upload_delete(const char *service_name, struct config *cfg, const struct upload_result *r) {
	char *url = NULL;
	bool needs_auth = false;
	int rc = upload_delete_target(service_name, cfg, r, &url, &needs_auth);
	if (rc == 0) rc = upload_delete_url(service_name, cfg, url, needs_auth);
	free(url);
	return rc;
}

int upload_perform(const char *service_name, const char *file_path,
				   struct config *cfg, bool chunked, struct upload_result *out) {
	upload_result_free(out);

	const struct service *svc = gup_find_service(service_name);
	if (!svc) {
		struct sxcu_uploader u = {0};
		if (sxcu_dir_lookup(service_name, &u) == 0) {
			int rc = sxcu_upload(&u, file_path, out);
			sxcu_free(&u);
			return rc;
		}
		log_debug("unknown service: %s", service_name);
		return -1;
	}

	const char *url = svc->url;
	if (!url) {
		url = config_get(cfg, "services.zipline.domain");
		if (!url) {
			log_debug("zipline requires services.zipline.domain");
			return -1;
		}
	}

	const char *auth = gup_resolve_auth(cfg, svc->name);
	if (!auth) return -1;

	if (strcmp(svc->name, "zipline") == 0) {
		const char *cv = config_get(cfg, "services.zipline.chunked");
		if (chunked || (cv && strcmp(cv, "true") == 0))
			return zipline_upload_partial(url, auth, cfg, file_path, out);
	}

	CURL *curl = curl_easy_init();
	if (!curl) {
		log_error("curl_easy_init failed");
		return -1;
	}

	curl_mime *mime = curl_mime_init(curl);
	curl_mimepart *part = curl_mime_addpart(mime);
	curl_mime_name(part, "file");
	curl_mime_filedata(part, file_path);

	if (strcmp(svc->name, "nest") == 0) {
		const char *folder = config_get(cfg, "services.nest.folder");
		if (folder) {
			curl_mimepart *fp = curl_mime_addpart(mime);
			curl_mime_name(fp, "folder");
			curl_mime_data(fp, folder, CURL_ZERO_TERMINATED);
		}
	}

	struct curl_slist *headers = NULL;
	bool hdr_oom = false;
	if (svc->auth_in_form) {
		curl_mimepart *ap = curl_mime_addpart(mime);
		curl_mime_name(ap, svc->auth_name);
		curl_mime_data(ap, auth, CURL_ZERO_TERMINATED);
	} else {
		headers = upload_header_append(headers, svc->auth_name, auth, &hdr_oom);
	}

	if (strcmp(svc->name, "zipline") == 0 && cfg) {
		headers = zipline_option_headers(cfg, headers, &hdr_oom);
	}

	if (hdr_oom) {
		log_error("upload: header allocation failed");
		curl_slist_free_all(headers);
		curl_mime_free(mime);
		curl_easy_cleanup(curl);
		return -1;
	}

	struct grabit_buf body = {0};
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, upload_curl_buf_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
	upload_curl_common(curl);

	log_info("uploading %s to %s ...", grabit_basename(file_path), svc->name);
	char safe_url[512];
	grabit_redact_url(url, safe_url, sizeof safe_url);
	log_debug("POST %s", safe_url);
	CURLcode rc = curl_easy_perform(curl);
	upload_progress_finish();
	long http_code = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	out->http_code = http_code;
	out->body = body.data;
	body.data = NULL;

	curl_slist_free_all(headers);
	curl_mime_free(mime);
	curl_easy_cleanup(curl);

	if (rc != CURLE_OK) {
		out->curl_code = (int)rc;
		upload_log_curl_failure((int)rc);
		return -1;
	}
	if (http_code == 413 && strcmp(svc->name, "zipline") == 0) {
		log_info("zipline: upload rejected as too large (HTTP 413); retrying in chunks");
		upload_result_free(out);
		return zipline_upload_partial(url, auth, cfg, file_path, out);
	}
	if (http_code != 200) {
		upload_log_http_failure(http_code, out->body);
		return -1;
	}

	struct json_object *root = out->body
								   ? json_tokener_parse(out->body)
								   : NULL;
	if (!root || json_object_get_type(root) != json_type_object) {
		log_error("invalid JSON response from %s", svc->name);
		upload_log_response_body(out->body);
		if (root) json_object_put(root);
		return -1;
	}

	out->url = extract_url(root, svc->json_path);
	json_object_put(root);

	if (!out->url) {
		log_error("could not find %s in %s response", svc->json_path, svc->name);
		upload_log_response_body(out->body);
		return -1;
	}
	return 0;
}
