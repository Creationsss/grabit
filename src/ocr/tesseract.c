// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ocr/ocr.h"

#include "config/config.h"
#include "util/log.h"
#include "util/util.h"

#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

static bool path_looks_like_game(const char *path) {
	if (!path) return false;
	return strstr(path, "/games/") != NULL ||
		   strstr(path, "/Sauerbraten/") != NULL ||
		   strstr(path, "/tesseract-engine") != NULL;
}

static int grabit_ocr_check(const char *bin) {
	if (!bin || !bin[0]) return -1;

	char resolved[4096];
	if (grabit_resolve_in_path(bin, resolved, sizeof resolved) != 0) return -1;
	if (path_looks_like_game(resolved)) {
		log_debug("ocr: rejecting %s (looks like Tesseract FPS game path)", resolved);
		return -1;
	}

	char *argv[] = {(char *)bin, (char *)"--version", NULL};
	struct grabit_buf buf = {0};
	int status = 0;
	if (grabit_spawn_capture(argv, true, 1024, &buf, NULL, &status) != 0) {
		grabit_buf_free(&buf);
		return -1;
	}
	const char *out = buf.data ? buf.data : "";
	int rc = -1;
	if (!WIFEXITED(status)) {
		log_debug("ocr: tesseract --version killed by signal %d", WTERMSIG(status));
		goto done;
	}
	int code = WEXITSTATUS(status);
	log_debug("ocr: %s --version exit=%d output=%.80s", bin, code, out);
	if (code != 0) goto done;
	if (!strstr(out, "tesseract") && !strstr(out, "Tesseract")) {
		log_error("ocr: `%s` --version did not look like Tesseract OCR", bin);
		goto done;
	}
	if (!strstr(out, "leptonica")) {
		log_error("ocr: `%s` is not tesseract OCR; point ocr.tesseract at the real "
				  "one: grabit set ocr.tesseract <path>",
				  bin);
		goto done;
	}
	rc = 0;
done:
	grabit_buf_free(&buf);
	return rc;
}

static bool lang_has_line(const char *list, const char *lang, size_t lang_len) {
	const char *p_line = list;
	while (p_line && *p_line) {
		const char *nl = strchr(p_line, '\n');
		size_t len = nl ? (size_t)(nl - p_line) : strlen(p_line);
		while (len > 0 && (p_line[len - 1] == '\r' || p_line[len - 1] == ' ' ||
						   p_line[len - 1] == '\t'))
			len--;
		if (len == lang_len && strncmp(p_line, lang, lang_len) == 0) return true;
		if (!nl) break;
		p_line = nl + 1;
	}
	return false;
}

int grabit_ocr_has_lang(const char *bin, const char *lang) {
	if (!bin || !bin[0] || !lang || !lang[0]) return -1;

	char *argv[] = {(char *)bin, (char *)"--list-langs", NULL};
	struct grabit_buf buf = {0};
	int status = 0;
	if (grabit_spawn_capture(argv, true, 1 << 16, &buf, NULL, &status) != 0 ||
		!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !buf.data) {
		grabit_buf_free(&buf);
		return -1;
	}

	int found = 0;
	const char *comp = lang;
	while (found == 0) {
		const char *plus = strchr(comp, '+');
		size_t lang_len = plus ? (size_t)(plus - comp) : strlen(comp);
		if (lang_len > 0 && !lang_has_line(buf.data, comp, lang_len)) found = -1;
		if (!plus) break;
		comp = plus + 1;
	}
	grabit_buf_free(&buf);
	return found;
}

static char *run(const char *bin, const char *path, const char *lang, bool tsv, int psm,
				 int thresh) {
	if (!bin || !bin[0] || !path || !path[0]) return NULL;
	if (!lang || !lang[0]) lang = "eng";

	char psm_s[16];
	snprintf(psm_s, sizeof psm_s, "%d", psm);
	char thresh_s[40];
	snprintf(thresh_s, sizeof thresh_s, "thresholding_method=%d", thresh);
	char *argv[12] = {(char *)bin, (char *)path, (char *)"stdout", (char *)"-l", (char *)lang};
	int n = 5;
	if (psm > 0) {
		argv[n++] = (char *)"--psm";
		argv[n++] = psm_s;
	}
	if (thresh > 0) {
		argv[n++] = (char *)"-c";
		argv[n++] = thresh_s;
	}
	if (tsv) argv[n++] = (char *)"tsv";
	argv[n] = NULL;
	struct grabit_buf buf = {0};
	struct grabit_buf err = {0};
	int status = 0;
	int sp = grabit_spawn_capture_err(argv, &buf, &err, &status);
	bool failed = sp != 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
	if (err.data) {
		if (failed)
			log_error("ocr: tesseract: %s", err.data);
		else
			log_debug("ocr: tesseract: %s", err.data);
	}
	grabit_buf_free(&err);
	if (sp == 0 && !WIFEXITED(status))
		log_error("ocr: tesseract killed by signal %d", WTERMSIG(status));
	else if (sp == 0 && WEXITSTATUS(status) != 0)
		log_error("ocr: tesseract exited %d", WEXITSTATUS(status));
	if (failed) {
		grabit_buf_free(&buf);
		return NULL;
	}
	if (!buf.data) return strdup("");

	if (!tsv) buf.len = grabit_rstrip(buf.data, buf.len);
	return buf.data;
}

char *grabit_ocr_run(const char *bin, const char *path, const char *lang) {
	return run(bin, path, lang, false, 0, 0);
}

char *grabit_ocr_run_tsv(const char *bin, const char *path, const char *lang, int psm,
						 int thresh) {
	return run(bin, path, lang, true, psm, thresh);
}

const char *grabit_ocr_lang(struct config *cfg) {
	const char *lang = cfg ? config_get(cfg, "ocr.lang") : NULL;
	return lang && lang[0] ? lang : "eng";
}

enum grabit_ocr_find grabit_ocr_find_bin(struct config *cfg, const char **out) {
	*out = NULL;
	const char *bin = cfg ? config_get(cfg, "ocr.tesseract") : NULL;
	if (bin && bin[0]) {
		if (grabit_ocr_check(bin) != 0) return GRABIT_OCR_CONFIGURED_MISSING;
		*out = bin;
		return GRABIT_OCR_FOUND;
	}
	static const char *const CANDIDATES[] = {"tesseract-ocr", "tesseract", NULL};
	for (size_t i = 0; CANDIDATES[i]; i++) {
		if (grabit_ocr_check(CANDIDATES[i]) == 0) {
			*out = CANDIDATES[i];
			return GRABIT_OCR_FOUND;
		}
	}
	return GRABIT_OCR_NOT_INSTALLED;
}
