// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "util/util.h"

#include "util/log.h"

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
		if (r < 0 && errno == EINTR) continue;
		if (r <= 0) {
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
	long sz = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
	if (sz >= 0 && max_bytes && (size_t)sz > max_bytes) {
		fclose(f);
		errno = EFBIG;
		return -1;
	}
	char *buf = sz >= 0 && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)sz + 1) : NULL;
	size_t off = 0;
	while (buf && off < (size_t)sz) {
		size_t got = fread(buf + off, 1, (size_t)sz - off, f);
		if (got == 0) break;
		off += got;
	}
	bool ok = buf && !ferror(f) && off == (size_t)sz;
	fclose(f);
	if (!ok) {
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
