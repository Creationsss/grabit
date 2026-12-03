// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "ocr/ocr.h"

#include "config/config.h"
#include "log.h"
#include "util/util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TRANS_BIN "trans"
#define TRANSLATE_TIMEOUT_MS 20000

static void strip_ansi(char *s) {
	char *w = s;
	const char *r = s;
	while (*r) {
		if (*r == '\x1b' && r[1] == '[') {
			r += 2;
			while (*r && !(*r >= 0x40 && *r <= 0x7e))
				r++;
			if (*r) r++;
			continue;
		}
		*w++ = *r++;
	}
	*w = '\0';
}

static char *grabit_translate_trans(const char *text, const char *target) {
	if (!text || !target || !target[0]) return NULL;
	if (!grabit_in_path(TRANS_BIN)) {
		log_error("translate: `%s` not found in $PATH", TRANS_BIN);
		return NULL;
	}

	struct sigaction prev_pipe, ign = {.sa_handler = SIG_IGN};
	sigemptyset(&ign.sa_mask);
	sigaction(SIGPIPE, &ign, &prev_pipe);

	int in_p[2], out_p[2];
	if (pipe(in_p) != 0) {
		log_error("translate: pipe: %s", strerror(errno));
		sigaction(SIGPIPE, &prev_pipe, NULL);
		return NULL;
	}
	if (pipe(out_p) != 0) {
		log_error("translate: pipe: %s", strerror(errno));
		close(in_p[0]);
		close(in_p[1]);
		sigaction(SIGPIPE, &prev_pipe, NULL);
		return NULL;
	}

	pid_t pid = fork();
	if (pid < 0) {
		log_error("translate: fork: %s", strerror(errno));
		close(in_p[0]);
		close(in_p[1]);
		close(out_p[0]);
		close(out_p[1]);
		sigaction(SIGPIPE, &prev_pipe, NULL);
		return NULL;
	}
	if (pid == 0) {
		dup2(in_p[0], STDIN_FILENO);
		dup2(out_p[1], STDOUT_FILENO);
		close(in_p[0]);
		close(in_p[1]);
		close(out_p[0]);
		close(out_p[1]);
		char *argv[] = {
			(char *)TRANS_BIN,
			(char *)"-b",
			(char *)"-no-warn",
			(char *)"-no-ansi",
			(char *)"-t",
			(char *)target,
			NULL,
		};
		execvp(TRANS_BIN, argv);
		_exit(127);
	}
	close(in_p[0]);
	close(out_p[1]);

	int64_t deadline = grabit_now_ms() + TRANSLATE_TIMEOUT_MS;
	bool timed_out = false;

	int flags = fcntl(in_p[1], F_GETFL, 0);
	if (flags >= 0) fcntl(in_p[1], F_SETFL, flags | O_NONBLOCK);
	int in_fd = in_p[1];
	size_t tlen = strlen(text);
	const char *p = text;
	if (tlen == 0) {
		close(in_fd);
		in_fd = -1;
	}

	struct grabit_buf buf = {0};
	char chunk[4096];
	for (;;) {
		struct pollfd pfds[2] = {
			{.fd = out_p[0], .events = POLLIN},
			{.fd = in_fd, .events = POLLOUT},
		};
		int pr = grabit_poll_deadline(pfds, in_fd >= 0 ? 2 : 1, deadline);
		if (pr == 0) {
			timed_out = true;
			break;
		}
		if (pr < 0) break;
		if (in_fd >= 0 && pfds[1].revents) {
			ssize_t w = write(in_fd, p, tlen);
			if (w > 0) {
				p += w;
				tlen -= (size_t)w;
			}
			if (tlen == 0 || (w < 0 && errno != EINTR && errno != EAGAIN)) {
				close(in_fd);
				in_fd = -1;
			}
		}
		if (!pfds[0].revents) continue;
		ssize_t n = read(out_p[0], chunk, sizeof chunk);
		if (n < 0) {
			if (errno == EINTR || errno == EAGAIN) continue;
			break;
		}
		if (n == 0) break;
		if (buf.len + (size_t)n > (16u << 20) ||
			grabit_buf_putn(&buf, chunk, (size_t)n) != 0) {
			grabit_buf_free(&buf);
			if (in_fd >= 0) close(in_fd);
			close(out_p[0]);
			kill(pid, SIGTERM);
			(void)grabit_reap_grace(pid, NULL, 2000);
			sigaction(SIGPIPE, &prev_pipe, NULL);
			log_error("translate: output too large or oom");
			return NULL;
		}
	}
	if (in_fd >= 0) close(in_fd);
	close(out_p[0]);
	int status = 0;
	if (timed_out) {
		log_error("translate: timed out after %ds; killing `%s`",
				  TRANSLATE_TIMEOUT_MS / 1000, TRANS_BIN);
		kill(pid, SIGTERM);
		(void)grabit_reap_grace(pid, &status, 2000);
	} else if (grabit_waitpid_intr(pid, &status) != 0) {
		grabit_buf_free(&buf);
		sigaction(SIGPIPE, &prev_pipe, NULL);
		return NULL;
	}
	sigaction(SIGPIPE, &prev_pipe, NULL);
	if (timed_out || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		grabit_buf_free(&buf);
		if (!timed_out) log_error("translate: `%s` exited non-zero", TRANS_BIN);
		return NULL;
	}

	if (!buf.data) {
		char *empty = malloc(1);
		if (empty) empty[0] = '\0';
		return empty;
	}
	buf.data[buf.len] = '\0';
	strip_ansi(buf.data);
	grabit_rstrip(buf.data, strlen(buf.data));
	return buf.data;
}

char *grabit_translate(const char *text, const char *target,
					   const struct grabit_translate_opts *opts) {
	const char *backend = opts && opts->backend ? opts->backend : "trans";
	if (strcmp(backend, "libretranslate") == 0)
		return grabit_translate_libre(text, target, opts->url, opts->api_key);
	if (strcmp(backend, "deepl") == 0)
		return grabit_translate_deepl(text, target, opts->url, opts->api_key);
	return grabit_translate_trans(text, target);
}

const char *grabit_translate_setup(struct config *cfg, const char *target,
								   struct grabit_translate_opts *opts) {
	if (!target || !target[0]) target = config_get(cfg, "translate.target");
	if (!target || !target[0]) target = "en";
	const char *backend = config_get(cfg, "translate.backend");
	const char *api_key = getenv("GRABIT_TRANSLATE_KEY");
	if (!api_key || !api_key[0]) api_key = config_get(cfg, "translate.api_key");
	*opts = (struct grabit_translate_opts){
		.backend = backend ? backend : "trans",
		.url = config_get(cfg, "translate.url"),
		.api_key = api_key,
	};
	return target;
}

bool grabit_translate_available(const struct grabit_translate_opts *opts) {
	return strcmp(opts->backend, TRANS_BIN) != 0 || grabit_in_path(TRANS_BIN);
}
