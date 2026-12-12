// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "config/internal.h"
#include "config/patch_lines.h"
#include "util/paths.h"
#include "util/util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFG_MAX_FILE (1u << 20)

static bool is_bare_safe(const char *v) {
	if (strcmp(v, "true") == 0 || strcmp(v, "false") == 0) return true;
	const char *p = v;
	if (*p == '-') p++;
	if (*p == '0' && p[1] && p[1] != '.') return false;
	bool digits = false;
	while (*p >= '0' && *p <= '9') {
		p++;
		digits = true;
	}
	if (!digits) return false;
	if (*p == '.') {
		p++;
		if (!(*p >= '0' && *p <= '9')) return false;
		while (*p >= '0' && *p <= '9')
			p++;
	}
	return *p == '\0';
}

static bool emit_kv(struct grabit_buf *out, const char *lhs, size_t lhs_len,
					const char *key, const char *value, bool prefer_bare,
					const char *comment, size_t comment_len) {
	if (lhs_len > 0) {
		if (grabit_buf_putn(out, lhs, lhs_len) != 0) return false;
	} else {
		const char *dot = strrchr(key, '.');
		gcfg_emit_key(out, dot ? dot + 1 : key);
		if (grabit_buf_putc(out, ' ') != 0) return false;
	}
	if (grabit_buf_puts(out, "= ") != 0) return false;
	if (prefer_bare && is_bare_safe(value)) {
		if (grabit_buf_puts(out, value) != 0) return false;
	} else {
		gcfg_emit_value(out, key, value);
	}
	if (comment_len > 0) {
		if (grabit_buf_putc(out, ' ') != 0) return false;
		if (grabit_buf_putn(out, comment, comment_len) != 0) return false;
	}
	return grabit_buf_putc(out, '\n') == 0;
}

static bool key_matches(const char *full, const char *target, bool prefix) {
	return prefix ? strncmp(full, target, strlen(target)) == 0
				  : strcmp(cfg_canonical_key(full), target) == 0;
}

int cfg_file_edit(const char *path, const char *key, const char *value, bool prefix) {
	char *text = NULL;
	size_t len = 0;
	if (grabit_read_file(path, CFG_MAX_FILE, &text, &len) != 0) return -1;

	struct line *lines = NULL;
	size_t n_lines = 0;
	if (cfg_split_lines(text, len, &lines, &n_lines) != 0) {
		free(text);
		return -1;
	}

	const char *dot = strrchr(key, '.');
	char want_section[256] = {0};
	if (dot && !prefix) {
		size_t sl = (size_t)(dot - key);
		if (sl >= sizeof want_section) {
			free(lines);
			free(text);
			return -1;
		}
		memcpy(want_section, key, sl);
	}

	bool found = false;
	size_t insert_line = 0;
	bool have_insert = (want_section[0] == '\0');
	size_t want_len = strlen(want_section);
	size_t dotted_line = 0;
	const char *dotted_rel = NULL;
	{
		char section[256] = {0};
		bool in_want = have_insert;
		for (size_t i = 0; i < n_lines; i++) {
			char sec[256];
			bool is_header = cfg_line_is_section(&lines[i], sec, sizeof sec);
			if (is_header) {
				snprintf(section, sizeof section, "%s", sec);
				in_want = strcmp(section, want_section) == 0;
			}
			char full[512];
			bool is_kv = cfg_line_key(&lines[i], section, full, sizeof full);
			if (is_kv && key_matches(full, key, prefix)) found = true;
			size_t sl = strlen(section);
			if (is_kv && !in_want && want_len > 0 && sl < want_len &&
				strncmp(full, want_section, want_len) == 0 && full[want_len] == '.') {
				dotted_rel = sl > 0 ? key + sl + 1 : key;
				dotted_line = i + 1;
			}
			if (in_want && (is_header || is_kv)) {
				insert_line = i + 1;
				have_insert = true;
			}
		}
	}

	bool need_new = value && !found;
	bool use_dotted = !have_insert && dotted_rel;
	if (need_new && !have_insert) insert_line = use_dotted ? dotted_line : n_lines;

	struct grabit_buf out = {0};
	char section[256] = {0};

	for (size_t i = 0; i <= n_lines; i++) {
		if (need_new && i == insert_line) {
			if (!have_insert && !use_dotted) {
				if (out.len > 0 && out.data[out.len - 1] != '\n')
					grabit_buf_putc(&out, '\n');
				grabit_buf_putc(&out, '\n');
				if (gcfg_emit_section(&out, want_section, strlen(want_section)) != 0)
					goto oom;
			}
			if (use_dotted && grabit_buf_puts(&out, dotted_rel) != 0) goto oom;
			if (!emit_kv(&out, use_dotted ? " " : NULL, use_dotted, key, value,
						 false, NULL, 0))
				goto oom;
		}
		if (i == n_lines) break;

		char sec[256];
		if (cfg_line_is_section(&lines[i], sec, sizeof sec))
			snprintf(section, sizeof section, "%s", sec);

		char full[512];
		if (cfg_line_key(&lines[i], section, full, sizeof full) &&
			key_matches(full, key, prefix)) {
			if (!value) continue;
			const char *p = lines[i].p;
			size_t plen = lines[i].len;
			const char *eq = memchr(p, '=', plen);
			size_t lhs_len = (size_t)(eq - p);
			const char *rhs = eq + 1;
			size_t rhs_len = plen - lhs_len - 1;
			size_t vend = cfg_value_end(rhs, rhs_len);
			const char *comment = rhs + vend;
			size_t comment_len = rhs_len - vend;
			cfg_trim(&comment, &comment_len);
			if (comment_len > 0 && comment[0] != '#') comment_len = 0;
			const char *vs = rhs;
			size_t vlen = rhs_len;
			cfg_trim(&vs, &vlen);
			bool was_bare = vlen > 0 && *vs != '"' && *vs != '\'';
			if (!emit_kv(&out, p, lhs_len, key, value, was_bare, comment, comment_len))
				goto oom;
			continue;
		}

		if (grabit_buf_putn(&out, lines[i].p, lines[i].len) != 0) goto oom;
		if (grabit_buf_putc(&out, '\n') != 0) goto oom;
	}

	int rc = paths_atomic_write(path, out.data ? out.data : "\n", out.len ? out.len : 1);
	grabit_buf_free(&out);
	free(lines);
	free(text);
	return rc;

oom:
	grabit_buf_free(&out);
	free(lines);
	free(text);
	return -1;
}
