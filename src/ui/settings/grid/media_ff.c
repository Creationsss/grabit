// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/grid/media.h"

#include "util/util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define LOG_CAP 16384

size_t media_ff_argv(char **argv, const char *ffmpeg, const char *const *pre, const char *src,
					 char *fsrc, size_t n, const char *const *tail) {
	size_t i = 0;
	argv[i++] = (char *)ffmpeg;
	argv[i++] = (char *)"-hide_banner";
	argv[i++] = (char *)"-nostdin";
	for (size_t k = 0; pre && pre[k]; k++)
		argv[i++] = (char *)pre[k];
	argv[i++] = (char *)"-protocol_whitelist";
	if (media_is_url(src)) {
		argv[i++] = (char *)"http,https,tcp,tls";
		argv[i++] = (char *)"-rw_timeout";
		argv[i++] = (char *)"10000000";
		argv[i++] = (char *)"-i";
		argv[i++] = (char *)src;
	} else {
		argv[i++] = (char *)"file";
		argv[i++] = (char *)"-i";
		snprintf(fsrc, n, "file:%s", src);
		argv[i++] = fsrc;
	}
	for (size_t k = 0; tail[k]; k++)
		argv[i++] = (char *)tail[k];
	argv[i] = NULL;
	return i;
}

pid_t media_spawn_ff(char *const argv[], int out, int err) {
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	if (posix_spawn_file_actions_init(&fa) != 0) return -1;
	if (posix_spawnattr_init(&at) != 0) {
		posix_spawn_file_actions_destroy(&fa);
		return -1;
	}
	sigset_t none, def;
	sigemptyset(&none);
	sigemptyset(&def);
	sigaddset(&def, SIGPIPE);
	posix_spawnattr_setsigmask(&at, &none);
	posix_spawnattr_setsigdefault(&at, &def);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
	posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
	if (out >= 0)
		posix_spawn_file_actions_adddup2(&fa, out, STDOUT_FILENO);
	else
		posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
	if (err >= 0)
		posix_spawn_file_actions_adddup2(&fa, err, STDERR_FILENO);
	else
		posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
	pid_t pid = -1;
	int rc = posix_spawnp(&pid, argv[0], &fa, &at, argv, environ);
	posix_spawnattr_destroy(&at);
	posix_spawn_file_actions_destroy(&fa);
	return rc == 0 ? pid : -1;
}

void media_stop_reap(pid_t pid) {
	kill(pid, SIGTERM);
	(void)grabit_reap_grace(pid, NULL, 500);
}

static void parse_info(const char *log, struct media_info *info) {
	const char *d = strstr(log, "Duration: ");
	int hh, mm;
	double ss;
	if (d && sscanf(d + 10, "%d:%d:%lf", &hh, &mm, &ss) == 3 && hh >= 0 && mm >= 0 && ss >= 0)
		info->secs = hh * 3600 + mm * 60 + (int)(ss + 0.5);
	const char *v = strstr(log, "Video: ");
	if (!v) return;
	for (const char *p = v; *p && *p != '\n'; p++) {
		if (!isdigit((unsigned char)*p) || p[-1] != ' ') continue;
		int w, h;
		if (sscanf(p, "%dx%d", &w, &h) == 2 && w > 0 && h > 0 && w < 20000 && h < 20000) {
			info->w = w;
			info->h = h;
			return;
		}
	}
}

int media_grab(const char *ffmpeg, const char *src, const char *dest, int max, int timeout_ms,
			   atomic_bool *stop, struct media_info *info) {
	*info = (struct media_info){.secs = -1};
	int ep[2];
	if (pipe2(ep, O_CLOEXEC) != 0) return -1;
	char scale[160], fsrc[PATH_MAX + 8];
	snprintf(scale, sizeof scale,
			 "scale=w='min(%d,iw)':h='min(%d,ih)':force_original_aspect_ratio=decrease", max, max);
	const char *const tail[] = {"-map", "0:v:0", "-frames:v", "1", "-vf", scale, "-f",
								"image2pipe", "-c:v", "png", "-y", dest, NULL};
	char *argv[MEDIA_MAX_ARGS];
	media_ff_argv(argv, ffmpeg, NULL, src, fsrc, sizeof fsrc, tail);
	pid_t pid = media_spawn_ff(argv, -1, ep[1]);
	close(ep[1]);
	if (pid < 0) {
		close(ep[0]);
		return -1;
	}
	char log[LOG_CAP];
	size_t len = 0;
	int64_t end = grabit_now_ms() + timeout_ms;
	bool killed = false;
	for (;;) {
		int64_t now = grabit_now_ms();
		if ((stop && atomic_load(stop)) || now >= end) {
			killed = true;
			break;
		}
		struct pollfd pf = {.fd = ep[0], .events = POLLIN};
		int r = grabit_poll_deadline(&pf, 1, end < now + 100 ? end : now + 100);
		if (r < 0) break;
		if (r == 0) continue;
		char buf[4096];
		ssize_t n = read(ep[0], buf, sizeof buf);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0) break;
		size_t take = len + (size_t)n < LOG_CAP ? (size_t)n : 0;
		memcpy(log + len, buf, take);
		len += take;
	}
	close(ep[0]);
	log[len] = '\0';
	parse_info(log, info);
	if (killed) {
		media_stop_reap(pid);
		return -1;
	}
	int status = 0;
	struct stat sb;
	if (grabit_waitpid_intr(pid, &status) == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
		stat(dest, &sb) == 0 && sb.st_size > 0)
		return 0;
	return 1;
}
