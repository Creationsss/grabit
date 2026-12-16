// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UTIL_H
#define GRABIT_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define GRABIT_MAX_PIXEL_SIDE 16384

int grabit_xasprintf(char **out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

int grabit_shm_anon(const char *tag, size_t size);

bool grabit_in_path(const char *bin);
int grabit_resolve_in_path(const char *bin, char *out, size_t cap);

int64_t grabit_now_ns(void);
int64_t grabit_now_ms(void);
int64_t grabit_file_mtime_ns(const char *path);
struct pollfd;
int grabit_poll_deadline(struct pollfd *fds, size_t n, int64_t deadline_ms);
int grabit_read_fd_all(int fd, size_t cap, int timeout_ms, char **out);
void grabit_sleep_secs(int secs);

const char *grabit_basename(const char *path);

int grabit_runtime_dir(char *out, size_t cap);
int grabit_runtime_file(const char *name, char *out, size_t cap);
int grabit_write_all(int fd, const void *buf, size_t n);
void grabit_timer_arm_ms(int fd, long delay_ms, long interval_ms);
void grabit_timer_drain(int fd);
bool grabit_process_alive(pid_t pid);
int grabit_self_exe(char *out, size_t cap);
int grabit_lock_acquire(const char *path);
void grabit_lock_release(int *fd, const char *path);
pid_t grabit_lock_owner(const char *path);

int grabit_waitpid_intr(pid_t pid, int *status);
int grabit_reap_grace(pid_t pid, int *status, int grace_ms);
void grabit_format_duration(long long secs, char *out, size_t n);

#include <stdatomic.h>
int grabit_waitpid_intr_stop(pid_t pid, int *status, atomic_int *stop);

size_t grabit_edit_distance(const char *a, const char *b);

size_t grabit_rstrip(char *s, size_t len);
int grabit_cmp_str(const void *a, const void *b);
void grabit_strv_free(char **v, size_t n);
void grabit_redact_url(const char *url, char *out, size_t cap);
size_t grabit_utf8_valid_prefix(const char *s, size_t n);
void grabit_utf8_repair(char *s);
size_t grabit_utf8_prev(const char *s, size_t at);
size_t grabit_utf8_next(const char *s, size_t len, size_t at);
size_t grabit_utf8_count(const char *s);
size_t grabit_utf8_decode(const char *s, size_t n, size_t i, uint32_t *cp);
size_t grabit_text_one_line(char *s, size_t max);
void grabit_tilde_path(const char *path, char *out, size_t n);
const char *grabit_join_names(const char *const *names);
bool grabit_confirm(bool assume_yes, const char *action);
char *grabit_url_with_path(const char *base, const char *path,
						   const char *default_scheme);
bool grabit_join_appendf(char *out, size_t cap, size_t *off, const char *sep,
						 const char *fmt, ...)
	__attribute__((format(printf, 5, 6)));

int grabit_hex_nybble(char c);
bool grabit_parse_hex_color(const char *s, uint32_t *out);

struct wl_shm;
struct wl_buffer;
struct grabit_shm_buf {
	struct wl_buffer *buffer;
	void *map;
	size_t size;
};
int grabit_shm_argb_buf(struct wl_shm *shm, const char *tag,
						int32_t pixel_w, int32_t pixel_h,
						struct grabit_shm_buf *out);
void grabit_shm_buf_destroy(struct grabit_shm_buf *b);

#define GRABIT_SHM_SLOTS 2

struct grabit_shm_slot {
	struct grabit_shm_buf buf;
	int32_t w;
	int32_t h;
	bool busy;
};

struct grabit_shm_pool {
	struct grabit_shm_slot slots[GRABIT_SHM_SLOTS];
};

struct grabit_shm_slot *grabit_shm_pool_next(struct wl_shm *shm, const char *tag,
											 struct grabit_shm_pool *p,
											 int32_t pixel_w, int32_t pixel_h);
void grabit_shm_pool_finish(struct grabit_shm_pool *p);
struct wl_surface;
void grabit_shm_slot_attach(struct wl_surface *surface, struct grabit_shm_slot *slot);

bool grabit_desktop_is(const char *needle);

struct grabit_buf {
	char *data;
	size_t len;
	size_t cap;
};

int grabit_buf_grow(struct grabit_buf *b, size_t need);
int grabit_buf_putn(struct grabit_buf *b, const void *s, size_t n);
int grabit_buf_puts(struct grabit_buf *b, const char *s);
int grabit_buf_putc(struct grabit_buf *b, char c);
void grabit_buf_free(struct grabit_buf *b);

struct grabit_job {
	pid_t pid;
	int fd;
	struct grabit_buf out;
};

int grabit_job_start(struct grabit_job *j, int (*fn)(int fd, void *arg), void *arg, bool own_group);
bool grabit_job_feed(struct grabit_job *j, int *status);
void grabit_job_stop(struct grabit_job *j);

int grabit_read_random(unsigned char *out, size_t n);
bool grabit_same_file(const char *a, const char *b);
int grabit_read_file(const char *path, size_t max_bytes, char **out, size_t *out_len);

int grabit_spawn_capture(char *const argv[], bool merge_stderr, size_t max_bytes,
						 struct grabit_buf *out, bool *capped, int *status);
int grabit_spawn_capture_err(char *const argv[], struct grabit_buf *out, struct grabit_buf *err,
							 int *status);

void grabit_install_signal_handler(int sig, void (*handler)(int));
void grabit_ignore_signal(int sig);
int grabit_fork_detached(void);
int grabit_xdg_open(const char *target);
void grabit_quiet_stdio(void);

#endif
