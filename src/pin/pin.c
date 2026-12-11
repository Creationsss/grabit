// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "app/exit.h"
#include "notify/notify.h"
#include "pin/pin_state.h"
#include "util/log.h"
#include "util/rect.h"
#include "util/util.h"
#include "wl/wl.h"

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include <cairo/cairo.h>
#include <wayland-client.h>

static volatile sig_atomic_t g_term = 0;
static void on_term(int sig) {
	(void)sig;
	g_term = 1;
}

static int32_t clamp0(int32_t v, int32_t hi) {
	if (hi < 0) hi = 0;
	return v < 0 ? 0 : (v > hi ? hi : v);
}

static void compute_centered_jitter(int32_t img_w, int32_t img_h,
									int32_t out_w, int32_t out_h,
									int32_t *mx_out, int32_t *my_out) {
	uint32_t seed = (uint32_t)getpid() ^ (uint32_t)time(NULL);
	int32_t jx = (int32_t)((seed * 2654435761u) % 241u) - 120;
	int32_t jy = (int32_t)((seed * 40503u) % 241u) - 120;
	*mx_out = clamp0((out_w - img_w) / 2 + jx, out_w - img_w);
	*my_out = clamp0((out_h - img_h) / 2 + jy, out_h - img_h);
}

static void place_transient(struct pin_state *st, const struct grabit_output *o,
							const char *pos) {
	if (!pos || !pos[0]) pos = "top-right";
	bool is_top = strncmp(pos, "top", 3) == 0;
	bool is_bottom = strncmp(pos, "bottom", 6) == 0;
	bool is_left = strstr(pos, "left") != NULL;
	bool is_right = strstr(pos, "right") != NULL;
	int32_t m = PIN_TRANSIENT_MARGIN;

	if (is_left)
		st->px = o->x + m;
	else if (is_right)
		st->px = o->x + o->logical_width - st->width - m;
	else
		st->px = o->x + (o->logical_width - st->width) / 2;

	if (is_top)
		st->py = o->y + m;
	else if (is_bottom)
		st->py = o->y + o->logical_height - st->height - m;
	else
		st->py = o->y + (o->logical_height - st->height) / 2;
}

int gpin_main(cairo_surface_t *img, bool have_rect, struct rect r,
			  bool transient, int dismiss_secs,
			  const struct transient_extras *te) {
	grabit_install_signal_handler(SIGTERM, on_term);
	grabit_install_signal_handler(SIGINT, on_term);
	grabit_install_signal_handler(SIGHUP, on_term);

	struct grabit_wl_state wls;
	if (grabit_wl_init(&wls) != 0) return GRABIT_EXIT_UNSUPPORTED;
	if (!wls.layer_shell || !wls.compositor) {
		grabit_wl_finish(&wls);
		return 1;
	}
	if (wls.n_outputs == 0) {
		log_error("pin: no outputs available; cannot show card");
		notify_send(&(struct notify_opts){
			.summary = "Show failed",
			.body = "no monitor is connected",
			.force = true,
		});
		grabit_wl_finish(&wls);
		return 1;
	}

	struct pin_state st = {0};
	st.wls = &wls;
	st.image = img;
	st.img_w = cairo_image_surface_get_width(img);
	st.img_h = cairo_image_surface_get_height(img);
	st.cursor_scale = 1;
	st.ipc_fd = -1;
	st.ipc_lock_fd = -1;
	st.dismiss_timer_fd = -1;
	st.dismiss_secs = dismiss_secs;
	st.transient = transient;
	if (transient && te && te->hover_caption && te->hover_caption[0]) {
		st.hover_caption = te->hover_caption;
		st.clickable = true;
	}
	if (transient && te && te->click_open && te->click_open[0]) {
		st.click_open = te->click_open;
		st.clickable = true;
	}

	struct grabit_output *target = have_rect ? grabit_wl_output_at(&wls, r.x, r.y) : NULL;
	if (!target && transient && te && te->output_name && te->output_name[0]) {
		target = grabit_wl_output_by_name(&wls, te->output_name);
		if (!target)
			log_warn("show: output `%s` not found; falling back to primary",
					 te->output_name);
	}
	if (!target) target = grabit_wl_primary_output(&wls);

	int32_t tscale = grabit_output_scale(target);
	if (have_rect) {
		st.width = r.w;
		st.height = r.h;
		st.px = r.x;
		st.py = r.y;
	} else {
		st.width = st.img_w / tscale;
		st.height = st.img_h / tscale;
		if (st.width <= 0) st.width = st.img_w;
		if (st.height <= 0) st.height = st.img_h;
		if (transient) {
			place_transient(&st, target, te ? te->position : NULL);
		} else {
			int32_t mx = 0, my = 0;
			compute_centered_jitter(st.width, st.height, target->logical_width,
									target->logical_height, &mx, &my);
			st.px = target->x + mx;
			st.py = target->y + my;
		}
	}

	st.target = target;
	st.outputs_serial = wls.outputs_serial;
	pin_sync_outputs(&st);
	if (st.n == 0) {
		grabit_wl_finish(&wls);
		return 1;
	}

	pin_input_attach(&st);
	pin_cursor_load(&st);

	if (!transient) {
		if (pin_ipc_open(&st) != 0) {
			log_warn("pin: ipc disabled (grab/release won't reach this pin)");
		}
	} else if (dismiss_secs > 0) {
		st.dismiss_timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
		if (st.dismiss_timer_fd < 0) {
			log_warn("pin: timerfd_create failed (%s); card will stay until replaced",
					 strerror(errno));
		} else {
			grabit_timer_arm_ms(st.dismiss_timer_fd, dismiss_secs * 1000L, 0);
		}
	}

	while (!st.finished && !g_term) {
		int fd = st.ipc_fd >= 0 ? st.ipc_fd : st.dismiss_timer_fd;
		bool fd_ready = false;
		if (grabit_wl_pump_fd(&wls, -1, fd, &fd_ready) != 0) {
			log_warn("pin: lost wayland connection");
			break;
		}

		if (st.outputs_serial != wls.outputs_serial) {
			st.outputs_serial = wls.outputs_serial;
			pin_sync_outputs(&st);
		}

		if (fd_ready && fd == st.ipc_fd) {
			pin_ipc_handle(&st);
		} else if (fd_ready) {
			grabit_timer_drain(st.dismiss_timer_fd);
			st.finished = true;
		}
	}

	if (st.dismiss_timer_fd >= 0) close(st.dismiss_timer_fd);
	pin_ipc_close(&st);
	pin_cursor_destroy(&st);
	pin_outputs_finish(&st);
	if (st.pointer) wl_pointer_release(st.pointer);
	if (st.touch) wl_touch_release(st.touch);
	wl_display_roundtrip(wls.display);
	grabit_wl_finish(&wls);
	if (st.image) cairo_surface_destroy(st.image);
	return 0;
}
