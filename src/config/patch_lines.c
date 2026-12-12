// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "config/patch_lines.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cfg_trim(const char **p, size_t *len) {
	while (*len > 0 && (**p == ' ' || **p == '\t')) {
		(*p)++;
		(*len)--;
	}
	while (*len > 0) {
		char c = (*p)[*len - 1];
		if (c != ' ' && c != '\t' && c != '\r') break;
		(*len)--;
	}
}

static void unquote(const char **p, size_t *len) {
	if (*len >= 2 && ((**p == '"' && (*p)[*len - 1] == '"') ||
					  (**p == '\'' && (*p)[*len - 1] == '\''))) {
		(*p)++;
		*len -= 2;
	}
}

bool cfg_line_is_section(const struct line *l, char *out, size_t cap) {
	const char *p = l->p;
	size_t len = l->len;
	cfg_trim(&p, &len);
	if (len < 2 || p[0] != '[') return false;
	char quote = 0;
	for (size_t i = 0; i < len; i++) {
		if (quote) {
			if (p[i] == quote) quote = 0;
		} else if (p[i] == '"' || p[i] == '\'') {
			quote = p[i];
		} else if (p[i] == '#') {
			len = i;
			break;
		}
	}
	cfg_trim(&p, &len);
	if (len < 2 || p[len - 1] != ']') return false;
	p++;
	len -= 2;
	cfg_trim(&p, &len);

	size_t off = 0;
	while (len > 0) {
		const char *seg = p;
		size_t seglen = 0;
		bool quoted = (*p == '"' || *p == '\'');
		if (quoted) {
			char q = *p;
			seglen = 1;
			while (seglen < len && p[seglen] != q)
				seglen++;
			if (seglen < len) seglen++;
		} else {
			while (seglen < len && p[seglen] != '.')
				seglen++;
		}
		const char *s = seg;
		size_t sl = seglen;
		cfg_trim(&s, &sl);
		unquote(&s, &sl);
		if (off + sl + 2 >= cap) return false;
		if (off > 0) out[off++] = '.';
		memcpy(out + off, s, sl);
		off += sl;

		p += seglen;
		len -= seglen;
		cfg_trim(&p, &len);
		if (len > 0 && *p == '.') {
			p++;
			len--;
			cfg_trim(&p, &len);
		}
	}
	out[off] = '\0';
	return true;
}

bool cfg_line_key(const struct line *l, const char *section, char *out, size_t cap) {
	const char *p = l->p;
	size_t len = l->len;
	cfg_trim(&p, &len);
	if (len == 0 || *p == '#' || *p == '[') return false;

	const char *eq = memchr(p, '=', len);
	if (!eq) return false;
	const char *k = p;
	size_t klen = (size_t)(eq - p);
	cfg_trim(&k, &klen);
	unquote(&k, &klen);
	if (klen == 0) return false;

	int n = section[0] ? snprintf(out, cap, "%s.%.*s", section, (int)klen, k)
					   : snprintf(out, cap, "%.*s", (int)klen, k);
	return n > 0 && (size_t)n < cap;
}

size_t cfg_value_end(const char *p, size_t len) {
	size_t i = 0;
	while (i < len && (p[i] == ' ' || p[i] == '\t'))
		i++;
	if (i >= len) return i;
	if (p[i] == '"' || p[i] == '\'') {
		char q = p[i++];
		while (i < len) {
			if (p[i] == '\\' && q == '"' && i + 1 < len) {
				i += 2;
				continue;
			}
			if (p[i] == q) return i + 1;
			i++;
		}
		return i;
	}
	if (p[i] == '[') {
		int depth = 0;
		while (i < len) {
			if (p[i] == '[')
				depth++;
			else if (p[i] == ']' && --depth == 0)
				return i + 1;
			i++;
		}
		return i;
	}
	size_t end = i;
	while (i < len && p[i] != '#') {
		if (p[i] != ' ' && p[i] != '\t') end = i + 1;
		i++;
	}
	return end;
}
int cfg_split_lines(char *text, size_t len, struct line **out, size_t *n_out) {
	size_t n = 0;
	for (size_t i = 0; i < len; i++)
		if (text[i] == '\n') n++;
	if (len > 0 && text[len - 1] != '\n') n++;

	struct line *lines = calloc(n ? n : 1, sizeof *lines);
	if (!lines) return -1;

	size_t idx = 0, start = 0;
	for (size_t i = 0; i < len; i++) {
		if (text[i] != '\n') continue;
		lines[idx].p = text + start;
		lines[idx].len = i - start;
		idx++;
		start = i + 1;
	}
	if (start < len) {
		lines[idx].p = text + start;
		lines[idx].len = len - start;
		idx++;
	}
	*out = lines;
	*n_out = idx;
	return 0;
}
