// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/internal.h"

#include "ui/settings/hist.h"
#include "ui/settings/jobs.h"
#include "util/util.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

pid_t set_spawn_self(struct settings_state *st, const struct set_spawn *opt,
					 const char *const *args) {
	char self[1024];
	if (grabit_self_exe(self, sizeof self) != 0) {
		set_toast(st, "Could not find the grabit binary");
		return -2;
	}
	char *argv[8] = {self};
	for (size_t i = 0; args[i] && i + 2 < sizeof argv / sizeof *argv; i++)
		argv[i + 1] = (char *)args[i];
	pid_t pid = fork();
	if (pid == 0) {
		grabit_quiet_stdio();
		if (opt && opt->out_fd >= 0) dup2(opt->out_fd, STDOUT_FILENO);
		if (opt && opt->prog_fd >= 0) {
			dup2(opt->prog_fd, SET_PROGRESS_FD);
			setenv("GRABIT_PROGRESS_FD", SET_PROGRESS_FD_STR, 1);
		}
		if (opt && opt->env) setenv("GRABIT_CONFIG", opt->env, 1);
		execv(self, argv);
		_exit(127);
	}
	return pid;
}

int set_reap(pid_t *pid) {
	if (*pid <= 0) return -1;
	int status = 0;
	pid_t w = waitpid(*pid, &status, WNOHANG);
	if (w == 0 || (w < 0 && errno == EINTR)) return -1;
	bool ok = (w < 0 && errno == ECHILD) ||
			  (w == *pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	*pid = 0;
	return ok;
}

bool set_history_poll(struct settings_state *st) {
	int del = set_reap(&st->hist_pid), up = set_reap(&st->up_pid);
	if (del == 1)
		set_toast(st, "Deleted %s", st->hist_job_name);
	else if (del == 0)
		set_toast(st, "Could not delete %s; details in grabit.log", st->hist_job_name);
	if (up == 1)
		set_toast(st, "Uploaded %s to %s", st->up_job_name, st->up_service);
	else if (up == 0)
		set_toast(st, "Could not upload %s to %s; details in grabit.log", st->up_job_name,
				  st->up_service);
	if (del < 0 && up < 0) return false;
	set_refresh_history(st);
	return true;
}
