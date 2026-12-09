// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "util/util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static int lock_open_current(const char *path) {
	for (int tries = 0; tries < 8; tries++) {
		int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
		if (fd < 0) return -1;
		if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
			close(fd);
			errno = EWOULDBLOCK;
			return -1;
		}
		struct stat fs, ps;
		if (fstat(fd, &fs) == 0 && stat(path, &ps) == 0 &&
			fs.st_dev == ps.st_dev && fs.st_ino == ps.st_ino)
			return fd;
		close(fd);
	}
	errno = EAGAIN;
	return -1;
}

int grabit_lock_acquire(const char *path) {
	int fd = lock_open_current(path);
	if (fd < 0) return -1;
	char buf[32];
	int n = snprintf(buf, sizeof buf, "%d\n", (int)getpid());
	if (ftruncate(fd, 0) != 0 || grabit_write_all(fd, buf, (size_t)n) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

void grabit_lock_release(int *fd, const char *path) {
	if (path && path[0]) unlink(path);
	if (*fd >= 0) close(*fd);
	*fd = -1;
}

pid_t grabit_lock_owner(const char *path) {
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0) return 0;
	if (flock(fd, LOCK_SH | LOCK_NB) == 0) {
		close(fd);
		return 0;
	}
	char buf[32] = {0};
	ssize_t r = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (r <= 0) return 0;
	long v = strtol(buf, NULL, 10);
	return v > 1 ? (pid_t)v : 0;
}
