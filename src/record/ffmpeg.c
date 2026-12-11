// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "record/ffmpeg.h"

#include "util/log.h"
#include "util/util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define COLOR_ARGS "-color_range", "tv", "-colorspace", "bt709", "-color_primaries", \
				   "bt709", "-color_trc", "iec61966-2-1"

static bool ffmpeg_has_fps_mode(const char *bin) {
	static char probed_bin[512];
	static bool supported;
	if (probed_bin[0] && strcmp(probed_bin, bin) == 0) return supported;

	char *const argv[] = {(char *)bin, (char *)"-hide_banner", (char *)"-nostdin", (char *)"-fps_mode",
						  (char *)"vfr", NULL};
	struct grabit_buf out = {0};
	bool ok = false;
	if (grabit_spawn_capture(argv, true, 1 << 16, &out, NULL, NULL) == 0)
		ok = !out.data || strstr(out.data, "Unrecognized option") == NULL;
	grabit_buf_free(&out);

	snprintf(probed_bin, sizeof probed_bin, "%s", bin);
	supported = ok;
	log_debug("recording: %s uses %s", bin, ok ? "-fps_mode" : "-vsync");
	return supported;
}

int spawn_ffmpeg(const char *ffmpeg_bin, const char *format, const char *preset,
				 const char *tune, const char *pix_fmt,
				 int width, int height, int fps, int crf,
				 const char *output_path,
				 pid_t *child_pid, int *write_fd) {
	const char *sync_flag = ffmpeg_has_fps_mode(ffmpeg_bin) ? "-fps_mode" : "-vsync";

	int p[2];
	if (pipe2(p, O_CLOEXEC) != 0) {
		log_error("pipe: %s", strerror(errno));
		return -1;
	}

	pid_t pid = fork();
	if (pid < 0) {
		log_error("fork: %s", strerror(errno));
		close(p[0]);
		close(p[1]);
		return -1;
	}

	if (pid == 0) {
		setpgid(0, 0);
		if (dup2(p[0], STDIN_FILENO) < 0) _exit(126);
		close(p[0]);
		close(p[1]);

		char size[32], rate[16], crf_s[8];
		snprintf(size, sizeof size, "%dx%d", width, height);
		snprintf(rate, sizeof rate, "%d", fps);
		snprintf(crf_s, sizeof crf_s, "%d", crf);

		const char *out_pix_fmt = (pix_fmt && pix_fmt[0]) ? pix_fmt : "yuv420p";

		const char *argv[48];
		size_t i = 0;
#define PUSH(...)                                                  \
	do {                                                           \
		const char *xs_[] = {__VA_ARGS__};                         \
		for (size_t k_ = 0; k_ < sizeof xs_ / sizeof xs_[0]; k_++) \
			argv[i++] = xs_[k_];                                   \
	} while (0)
		PUSH(ffmpeg_bin, "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr0",
			 "-s", size, "-framerate", rate, "-use_wallclock_as_timestamps", "1",
			 "-i", "-", sync_flag, "vfr");
		bool gif = strcmp(format, "gif") == 0;
		bool webm = strcmp(format, "webm") == 0;
		char vf[256];
		snprintf(vf, sizeof vf,
				 "crop=trunc(iw/2)*2:trunc(ih/2)*2,"
				 "scale=in_range=full:in_color_matrix=bt709:"
				 "out_range=tv:out_color_matrix=bt709:"
				 "flags=accurate_rnd+full_chroma_int+full_chroma_inp,"
				 "format=%s",
				 out_pix_fmt);
		PUSH("-vf", gif ? GIF_PALETTE_VF : vf);
		if (!gif) {
			if (webm)
				PUSH("-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "6",
					 "-row-mt", "1");
			else
				PUSH("-c:v", "libx264", "-preset", preset);
			if (!webm && tune && tune[0]) PUSH("-tune", tune);
			PUSH("-pix_fmt", out_pix_fmt, COLOR_ARGS, "-crf", crf_s);
			if (webm) PUSH("-b:v", "0");
		}
#undef PUSH
		argv[i++] = output_path;
		argv[i] = NULL;
		execvp(ffmpeg_bin, (char *const *)argv);
		_exit(127);
	}

	(void)setpgid(pid, pid);

	close(p[0]);
	(void)fcntl(p[1], F_SETPIPE_SZ, 1 << 20);
	*child_pid = pid;
	*write_fd = p[1];
	return 0;
}

int ffmpeg_exit_rc(int status, const char *step) {
	if (WIFEXITED(status)) {
		int code = WEXITSTATUS(status);
		if (code == 0) return 0;
		if (code == 127)
			log_error("ffmpeg not found in $PATH");
		else
			log_error("ffmpeg (%s) exited with code %d", step, code);
		return -1;
	}
	if (WIFSIGNALED(status)) {
		log_error("ffmpeg (%s) killed by signal %d", step, WTERMSIG(status));
		return -1;
	}
	log_error("ffmpeg (%s) did not run", step);
	return -1;
}

int wait_ffmpeg(pid_t pid) {
	int status = 0;
	if (grabit_waitpid_intr(pid, &status) != 0) return -1;
	return ffmpeg_exit_rc(status, "encode");
}

int ffmpeg_run(const char *ffmpeg_bin, char *const argv[], atomic_int *stop,
			   const char *step) {
	pid_t pid = fork();
	if (pid < 0) {
		log_error("fork: %s", strerror(errno));
		return -1;
	}
	if (pid == 0) {
		setpgid(0, 0);
		int devnull = open("/dev/null", O_RDONLY);
		if (devnull >= 0) {
			dup2(devnull, STDIN_FILENO);
			close(devnull);
		}
		execvp(ffmpeg_bin, argv);
		_exit(127);
	}
	(void)setpgid(pid, pid);

	int status = 0;
	if (grabit_waitpid_intr_stop(pid, &status, stop) != 0) return -1;
	return ffmpeg_exit_rc(status, step);
}

int compress_to_target_size(const char *ffmpeg_bin, const char *path,
							int max_mb, double duration_secs,
							atomic_int *stop) {
	if (duration_secs <= 0.0 || max_mb <= 0) return -1;

	long long target_bytes = (long long)max_mb * 1024 * 1024;
	long long target_bps = (long long)((double)target_bytes * 8.0 / duration_secs * 0.95);
	if (target_bps < 100000) target_bps = 100000;

	struct stat orig;
	mode_t orig_mode = 0644;
	if (stat(path, &orig) == 0) orig_mode = orig.st_mode & 07777;

	char *tmp_path = NULL;
	if (grabit_xasprintf(&tmp_path, "%s.compressing.mp4", path) != 0) return -1;
	(void)unlink(tmp_path);

	char bps_s[32];
	snprintf(bps_s, sizeof bps_s, "%lld", target_bps);
	const char *argv[] = {ffmpeg_bin, "-nostdin", "-loglevel", "error", "-y", "-i", path,
						  "-c:v", "libx264", "-b:v", bps_s, "-maxrate", bps_s, "-bufsize", bps_s,
						  "-preset", "medium", "-pix_fmt", "yuv420p", COLOR_ARGS, "-an",
						  tmp_path, NULL};
	if (ffmpeg_run(ffmpeg_bin, (char *const *)argv, stop, "compress") != 0) {
		unlink(tmp_path);
		free(tmp_path);
		return -1;
	}

	if (rename(tmp_path, path) != 0) {
		log_error("rename(%s -> %s): %s", tmp_path, path, strerror(errno));
		unlink(tmp_path);
		free(tmp_path);
		return -1;
	}
	(void)chmod(path, orig_mode);
	free(tmp_path);
	return 0;
}

static const char *format_encoder(const char *format) {
	if (strcmp(format, "webm") == 0) return "libvpx-vp9";
	if (strcmp(format, "gif") == 0) return NULL;
	return "libx264";
}

static bool ffmpeg_has_encoder(const char *bin, const char *enc) {
	char *const argv[] = {(char *)bin, (char *)"-hide_banner", (char *)"-loglevel",
						  (char *)"error", (char *)"-encoders", NULL};
	struct grabit_buf out = {0};
	bool capped = false;
	int status = 0;
	if (grabit_spawn_capture(argv, true, 1 << 20, &out, &capped, &status) != 0) {
		grabit_buf_free(&out);
		return true;
	}
	bool found = out.data && strstr(out.data, enc) != NULL;
	grabit_buf_free(&out);
	return found;
}

bool ffmpeg_explain_missing_encoder(const char *bin, const char *format) {
	const char *enc = format_encoder(format);
	if (!enc || ffmpeg_has_encoder(bin, enc)) return false;

	log_error("recording: `%s` has no %s encoder, which %s output needs",
			  bin, enc, format);
	static const char *const ALT[] = {"webm", "mp4", "gif"};
	for (size_t i = 0; i < sizeof ALT / sizeof ALT[0]; i++) {
		if (strcmp(ALT[i], format) == 0) continue;
		const char *aenc = format_encoder(ALT[i]);
		if (aenc && !ffmpeg_has_encoder(bin, aenc)) continue;
		log_error("  this ffmpeg can do %s: `grabit set recording.format %s`",
				  ALT[i], ALT[i]);
		break;
	}
	return true;
}
