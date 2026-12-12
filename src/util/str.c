// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "util/util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int grabit_hex_nybble(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

bool grabit_parse_hex_color(const char *s, uint32_t *out) {
	if (!s || !*s) return false;
	if (*s == '#') s++;
	size_t len = strlen(s);
	if (len != 6 && len != 3) return false;
	uint32_t v = 0;
	for (size_t i = 0; i < len; i++) {
		int d = grabit_hex_nybble(s[i]);
		if (d < 0) return false;
		v = len == 6 ? (v << 4) | (uint32_t)d : (v << 8) | ((uint32_t)d << 4) | (uint32_t)d;
	}
	*out = v & 0xFFFFFFu;
	return true;
}

size_t grabit_edit_distance(const char *a, const char *b) {
	size_t la = strlen(a), lb = strlen(b);
	if (la > 64 || lb > 64) return 999;
	size_t prev[66], curr[66];
	for (size_t j = 0; j <= lb; j++)
		prev[j] = j;
	for (size_t i = 1; i <= la; i++) {
		curr[0] = i;
		for (size_t j = 1; j <= lb; j++) {
			size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
			size_t del = prev[j] + 1;
			size_t ins = curr[j - 1] + 1;
			size_t sub = prev[j - 1] + cost;
			size_t m = del < ins ? del : ins;
			if (sub < m) m = sub;
			curr[j] = m;
		}
		for (size_t j = 0; j <= lb; j++)
			prev[j] = curr[j];
	}
	return prev[lb];
}

int grabit_cmp_str(const void *a, const void *b) {
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void grabit_strv_free(char **v, size_t n) {
	for (size_t i = 0; i < n; i++)
		free(v[i]);
	free(v);
}

size_t grabit_rstrip(char *s, size_t len) {
	while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
					   s[len - 1] == '\r' || s[len - 1] == '\n'))
		len--;
	s[len] = '\0';
	return len;
}

const char *grabit_join_names(const char *const *names) {
	static char buf[256];
	size_t off = 0;
	buf[0] = '\0';
	for (size_t i = 0; names[i]; i++)
		if (!grabit_join_appendf(buf, sizeof buf, &off, "|", "%s", names[i])) break;
	return buf;
}

bool grabit_join_appendf(char *out, size_t cap, size_t *off, const char *sep,
						 const char *fmt, ...) {
	if (!out || cap == 0 || *off >= cap - 1) return false;
	size_t start = *off;
	size_t at = start;

	int w = snprintf(out + at, cap - at, "%s", at ? sep : "");
	if (w < 0 || (size_t)w >= cap - at) {
		out[start] = '\0';
		return false;
	}
	at += (size_t)w;

	va_list ap;
	va_start(ap, fmt);
	w = vsnprintf(out + at, cap - at, fmt, ap);
	va_end(ap);
	if (w < 0 || (size_t)w >= cap - at) {
		out[start] = '\0';
		return false;
	}
	*off = at + (size_t)w;
	return true;
}

size_t grabit_utf8_prev(const char *s, size_t at) {
	if (at == 0) return 0;
	size_t i = at - 1;
	while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80)
		i--;
	return i;
}

size_t grabit_utf8_next(const char *s, size_t len, size_t at) {
	if (at >= len) return len;
	size_t i = at + 1;
	while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80)
		i++;
	return i;
}

size_t grabit_utf8_decode(const char *s, size_t n, size_t i, uint32_t *cp) {
	unsigned char c = (unsigned char)s[i];
	size_t len = c < 0xC0 ? 1 : c >= 0xF0 ? 4
							: c >= 0xE0	  ? 3
										  : 2;
	if (i + len > n) len = 1;
	uint32_t v = len == 1 ? c : len == 2 ? c & 0x1F
							: len == 3	 ? c & 0x0F
										 : c & 0x07;
	for (size_t k = 1; k < len; k++)
		v = v << 6 | ((unsigned char)s[i + k] & 0x3F);
	*cp = v;
	return len;
}

size_t grabit_utf8_count(const char *s) {
	size_t n = 0;
	for (; *s; s++)
		n += ((unsigned char)*s & 0xC0) != 0x80;
	return n;
}

void grabit_tilde_path(const char *path, char *out, size_t n) {
	const char *home = getenv("HOME");
	size_t hl = home ? strlen(home) : 0;
	if (path && hl > 1 && strncmp(path, home, hl) == 0 && path[hl] == '/')
		snprintf(out, n, "~%s", path + hl);
	else
		snprintf(out, n, "%s", path ? path : "");
}

size_t grabit_text_one_line(char *s, size_t max) {
	size_t n = 0;
	for (size_t i = 0; s[i] && n < max; i++) {
		if ((unsigned char)s[i] < 0x20) {
			if (s[i] != '\t') break;
			s[n++] = ' ';
			continue;
		}
		s[n++] = s[i];
	}
	return grabit_utf8_valid_prefix(s, n);
}

size_t grabit_utf8_valid_prefix(const char *s, size_t n) {
	if (!s) return 0;
	size_t i = 0, ok = 0;
	while (i < n) {
		unsigned char c = (unsigned char)s[i];
		size_t need;
		unsigned char lo = 0x80, hi = 0xBF;
		if (c < 0x80) {
			need = 0;
		} else if (c >= 0xC2 && c <= 0xDF) {
			need = 1;
		} else if (c >= 0xE0 && c <= 0xEF) {
			need = 2;
			if (c == 0xE0) lo = 0xA0;
			if (c == 0xED) hi = 0x9F;
		} else if (c >= 0xF0 && c <= 0xF4) {
			need = 3;
			if (c == 0xF0) lo = 0x90;
			if (c == 0xF4) hi = 0x8F;
		} else {
			return ok;
		}
		if (i + need >= n && need > 0) return ok;
		if (need > 0 && ((unsigned char)s[i + 1] < lo || (unsigned char)s[i + 1] > hi))
			return ok;
		for (size_t k = 2; k <= need; k++) {
			if (((unsigned char)s[i + k] & 0xC0) != 0x80) return ok;
		}
		i += need + 1;
		ok = i;
	}
	return ok;
}

void grabit_utf8_repair(char *s) {
	size_t n = strlen(s), i = 0;
	while (i < n) {
		i += grabit_utf8_valid_prefix(s + i, n - i);
		if (i < n) s[i++] = '?';
	}
}

void grabit_redact_url(const char *url, char *out, size_t cap) {
	if (!out || cap == 0) return;
	if (!url) {
		out[0] = '\0';
		return;
	}
	const char *q = strchr(url, '?');
	size_t n = q ? (size_t)(q - url) : strlen(url);
	if (n >= cap) n = cap - 1;
	memcpy(out, url, n);
	out[n] = '\0';
	if (q && n + 4 < cap) memcpy(out + n, "?...", 5);
}

char *grabit_url_with_path(const char *base, const char *path,
						   const char *default_scheme) {
	bool has_scheme =
		strncmp(base, "http://", 7) == 0 || strncmp(base, "https://", 8) == 0;
	size_t len = strlen(base);
	while (len > 0 && base[len - 1] == '/')
		len--;
	size_t plen = strlen(path);
	bool has_path = len >= plen && strncmp(base + len - plen, path, plen) == 0;
	const char *scheme = default_scheme && !has_scheme ? default_scheme : "";
	char *out = NULL;
	if (grabit_xasprintf(&out, "%s%.*s%s", scheme, (int)len, base,
						 has_path ? "" : path) != 0)
		return NULL;
	return out;
}
