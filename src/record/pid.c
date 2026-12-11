// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "record/pid.h"

#include "util/log.h"
#include "util/util.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <string.h>

static int g_pid_fd = -1;

static const char *pid_file_path(void) {
	static char path[256];
	if (grabit_runtime_file("grabit_recording.pid", path, sizeof path) != 0) {
		log_error("no usable runtime dir for the recording pid file");
		return NULL;
	}
	return path;
}

int write_pid_file(void) {
	const char *p = pid_file_path();
	if (!p) return -1;
	g_pid_fd = grabit_lock_acquire(p);
	return g_pid_fd < 0 ? -1 : 0;
}

void unlink_pid_file(void) {
	grabit_lock_release(&g_pid_fd, pid_file_path());
}

static int signal_running_recording(int sig, const char *what, bool quiet) {
	const char *p = pid_file_path();
	if (!p) return -1;
	pid_t prev = grabit_lock_owner(p);
	if (prev <= 0) {
		if (!quiet) log_error("no recording is running");
		return -1;
	}
	log_debug("%s recording (pid %d)", what, (int)prev);
	if (kill(prev, sig) != 0) {
		if (errno == EPERM)
			log_error("recording PID %d not owned by us; cannot signal", (int)prev);
		else
			log_error("kill(%d): %s", (int)prev, strerror(errno));
		return -1;
	}
	return 0;
}

int pause_running_recording(void) {
	return signal_running_recording(SIGUSR1, "pausing", false);
}

int stop_running_recording(void) {
	return signal_running_recording(SIGINT, "stopping", true);
}
