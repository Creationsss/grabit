// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "upload/upload.h"

#include "config/config.h"
#include "upload/internal.h"
#include "upload/sxcu.h"
#include "upload/zipline.h"
#include "util/json_path.h"
#include "util/log.h"
#include "util/util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <json-c/json.h>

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

const char *upload_missing_setting(struct config *cfg, const char *service) {
	const struct service *svc = gup_find_service(service);
	if (!svc) return NULL;
	if (!svc->url && !config_get(cfg, "services.zipline.domain")) return "services.zipline.domain";
	if (gup_lookup_auth(cfg, svc->name)) return NULL;
	static _Thread_local char key[64];
	snprintf(key, sizeof key, "services.%s.auth", svc->name);
	return key;
}

static int send_delete(const char *url, const char *method, struct curl_slist *headers) {
	CURL *curl = curl_easy_init();
	if (!curl) return -1;
	struct grabit_buf body = {0};
	upload_curl_setup(curl, url, headers, &body);
	curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);
	long http_code;
	CURLcode rc = upload_curl_perform(curl, &http_code);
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
		if (chunked || config_get_bool(cfg, "services.zipline.chunked", false))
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

	if (strcmp(svc->name, "zipline") == 0) headers = zipline_option_headers(cfg, headers, &hdr_oom);

	if (hdr_oom) {
		log_error("upload: header allocation failed");
		curl_slist_free_all(headers);
		curl_mime_free(mime);
		curl_easy_cleanup(curl);
		return -1;
	}

	struct grabit_buf body = {0};
	upload_curl_setup(curl, url, headers, &body);
	curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);

	log_info("uploading %s to %s ...", grabit_basename(file_path), svc->name);
	char safe_url[512];
	grabit_redact_url(url, safe_url, sizeof safe_url);
	log_debug("POST %s", safe_url);
	long http_code;
	CURLcode rc = upload_curl_perform(curl, &http_code);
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
		json_object_put(root);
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
