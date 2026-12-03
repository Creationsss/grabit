// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "util/util.h"

#include "log.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

int grabit_xasprintf(char **out, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	va_list ap2;
	va_copy(ap2, ap);
	int n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0) {
		va_end(ap2);
		*out = NULL;
		return -1;
	}
	*out = malloc((size_t)n + 1);
	if (!*out) {
		va_end(ap2);
		return -1;
	}
	vsnprintf(*out, (size_t)n + 1, fmt, ap2);
	va_end(ap2);
	return 0;
}

const char *grabit_basename(const char *path) {
	if (!path) return "";
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

int grabit_read_random(unsigned char *out, size_t n) {
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0) return -1;
	size_t off = 0;
	while (off < n) {
		ssize_t r = read(fd, out + off, n - off);
		if (r < 0) {
			if (errno == EINTR) continue;
			close(fd);
			return -1;
		}
		if (r == 0) {
			close(fd);
			return -1;
		}
		off += (size_t)r;
	}
	close(fd);
	return 0;
}

bool grabit_same_file(const char *a, const char *b) {
	if (!a || !b) return false;
	struct stat sa, sb;
	if (stat(a, &sa) != 0 || stat(b, &sb) != 0) return false;
	return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

int grabit_read_file(const char *path, size_t max_bytes, char **out, size_t *out_len) {
	if (!path || !out || !out_len) return -1;
	*out = NULL;
	*out_len = 0;
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return -1;
	}
	long sz = ftell(f);
	if (sz < 0) {
		fclose(f);
		return -1;
	}
	if (max_bytes && (size_t)sz > max_bytes) {
		fclose(f);
		errno = EFBIG;
		return -1;
	}
	if (fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return -1;
	}
	char *buf = malloc((size_t)sz + 1);
	if (!buf) {
		fclose(f);
		return -1;
	}
	size_t off = 0;
	while (off < (size_t)sz) {
		size_t got = fread(buf + off, 1, (size_t)sz - off, f);
		if (got == 0) break;
		off += got;
	}
	int err = ferror(f);
	fclose(f);
	if (err || off != (size_t)sz) {
		free(buf);
		return -1;
	}
	buf[sz] = '\0';
	*out = buf;
	*out_len = (size_t)sz;
	return 0;
}

int grabit_runtime_dir(char *out, size_t cap) {
	const char *xdg = getenv("XDG_RUNTIME_DIR");
	if (xdg && xdg[0] == '/') {
		struct stat s;
		if (stat(xdg, &s) == 0 && S_ISDIR(s.st_mode)) {
			int n = snprintf(out, cap, "%s", xdg);
			return (n > 0 && (size_t)n < cap) ? 0 : -1;
		}
	}
	char dir[64];
	int n = snprintf(dir, sizeof dir, "/tmp/grabit-%u", (unsigned)getuid());
	if (n <= 0 || (size_t)n >= sizeof dir) return -1;
	if (mkdir(dir, 0700) != 0 && errno != EEXIST) return -1;
	struct stat st;
	if (lstat(dir, &st) != 0) return -1;
	if (!S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
		(st.st_mode & 0777) != 0700)
		return -1;
	int m = snprintf(out, cap, "%s", dir);
	return (m > 0 && (size_t)m < cap) ? 0 : -1;
}

int grabit_runtime_file(const char *name, char *out, size_t cap) {
	char dir[512];
	if (grabit_runtime_dir(dir, sizeof dir) != 0) return -1;
	int n = snprintf(out, cap, "%s/%s", dir, name);
	return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

void grabit_timer_arm_ms(int fd, long delay_ms, long interval_ms) {
	struct itimerspec it = {
		.it_value = {.tv_sec = delay_ms / 1000, .tv_nsec = delay_ms % 1000 * 1000000L},
		.it_interval = {.tv_sec = interval_ms / 1000, .tv_nsec = interval_ms % 1000 * 1000000L},
	};
	timerfd_settime(fd, 0, &it, NULL);
}

void grabit_timer_drain(int fd) {
	uint64_t n;
	ssize_t r = read(fd, &n, sizeof n);
	(void)r;
}

int grabit_write_all(int fd, const void *buf, size_t n) {
	const uint8_t *p = buf;
	while (n > 0) {
		ssize_t w = write(fd, p, n);
		if (w < 0) {
			if (errno == EINTR) continue;
			return -1;
		}
		if (w == 0) return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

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
	uint32_t v = 0;
	if (len == 6) {
		for (int i = 0; i < 6; i++) {
			int d = grabit_hex_nybble(s[i]);
			if (d < 0) return false;
			v = (v << 4) | (uint32_t)d;
		}
		*out = v & 0xFFFFFFu;
		return true;
	}
	if (len == 3) {
		for (int i = 0; i < 3; i++) {
			int d = grabit_hex_nybble(s[i]);
			if (d < 0) return false;
			uint32_t dd = ((uint32_t)d << 4) | (uint32_t)d;
			v = (v << 8) | dd;
		}
		*out = v & 0xFFFFFFu;
		return true;
	}
	return false;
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

int64_t grabit_now_ns(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int64_t grabit_file_mtime_ns(const char *path) {
	struct stat sb;
	if (!path || stat(path, &sb) != 0) return 0;
	return (int64_t)sb.st_mtim.tv_sec * 1000000000 + sb.st_mtim.tv_nsec;
}

int64_t grabit_now_ms(void) {
	return grabit_now_ns() / 1000000;
}

void grabit_sleep_secs(int secs) {
	if (secs <= 0) return;
	log_info("waiting %ds before capturing", secs);
	struct timespec ts = {.tv_sec = secs, .tv_nsec = 0};
	while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

bool grabit_desktop_is(const char *needle) {
	const char *de = getenv("XDG_CURRENT_DESKTOP");
	if (!de || !de[0] || !needle) return false;
	for (const char *p = de; *p; p++) {
		size_t i = 0;
		while (needle[i] && p[i] &&
			   toupper((unsigned char)p[i]) == toupper((unsigned char)needle[i]))
			i++;
		if (!needle[i]) return true;
	}
	return false;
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

int grabit_poll_deadline(struct pollfd *fds, size_t n, int64_t deadline_ms) {
	for (;;) {
		int64_t remaining = deadline_ms - grabit_now_ms();
		if (remaining <= 0) return 0;
		int pr = poll(fds, (nfds_t)n, (int)remaining);
		if (pr >= 0) return pr;
		if (errno != EINTR) return -1;
	}
}

int grabit_read_fd_all(int fd, size_t cap, int timeout_ms, char **out) {
	struct grabit_buf buf = {0};
	char chunk[4096];
	int64_t deadline = grabit_now_ms() + timeout_ms;
	int rc = -1;
	for (;;) {
		struct pollfd pfd = {.fd = fd, .events = POLLIN};
		if (grabit_poll_deadline(&pfd, 1, deadline) <= 0) break;
		ssize_t n = read(fd, chunk, sizeof chunk);
		if (n < 0) {
			if (errno == EINTR || errno == EAGAIN) continue;
			break;
		}
		if (n == 0) {
			rc = 0;
			break;
		}
		if (buf.len + (size_t)n > cap || grabit_buf_putn(&buf, chunk, (size_t)n) != 0) break;
	}
	close(fd);
	if (rc != 0 || grabit_buf_putn(&buf, "", 1) != 0) {
		grabit_buf_free(&buf);
		return -1;
	}
	*out = buf.data;
	return 0;
}

bool grabit_confirm(bool assume_yes, const char *action) {
	if (assume_yes) return true;
	if (!isatty(STDIN_FILENO)) {
		log_error("%s: pass --yes to confirm", action);
		return false;
	}
	fprintf(stderr, "%s? [y/N] ", action);
	fflush(stderr);
	char buf[16];
	if (!fgets(buf, sizeof buf, stdin)) return false;
	return buf[0] == 'y' || buf[0] == 'Y';
}
