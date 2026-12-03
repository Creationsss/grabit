// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/region.h"

#include "config/config.h"
#include "cursor.h"
#include "log.h"
#include "region/edit_persist.h"
#include "region/toolbar_internal.h"
#include "region/window_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"
#include "wl/wl.h"
#include "wm/wm.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

static int region_run(struct grabit_wl_state *s, struct config *cfg,
					  const struct image *frozen,
					  bool annotate_mode, struct rect *out,
					  struct annotation_list *out_annos,
					  uint32_t *inout_color, int32_t *inout_width,
					  int32_t *inout_tool,
					  bool *out_choices_dirty, struct region_snap *out_snap,
					  const struct rect *preset,
					  const struct rect *snap_rects, size_t n_snap_rects,
					  const struct region_window_req *win) {
	if (!win && !s->layer_shell) {
		log_error("region: compositor lacks zwlr_layer_shell_v1; pick the area up "
				  "front with -F/--fullscreen[=<monitor>] or -L/--last");
		return -1;
	}
	if (!s->compositor) {
		log_error("region: compositor lacks wl_compositor (impossible?)");
		return -1;
	}
	if (!(s->seat_caps & (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_TOUCH)) ||
		!(s->seat_caps & WL_SEAT_CAPABILITY_KEYBOARD)) {
		log_error("region: seat needs a keyboard and either a pointer or touch");
		return -1;
	}

	struct ro_state st = {.wls = s, .frozen = frozen};
	textsel_init(&st.ts);
	st.annotate_mode = annotate_mode;
	st.out_annos = out_annos;
	st.current_tool = (inout_tool && *inout_tool >= 0 && *inout_tool < TOOL_COUNT)
						  ? (enum tool_kind) * inout_tool
						  : TOOL_PEN;
	st.picker_group = TB_NONE;
	for (int i = 0; i < TB_TOOL_GROUP_COUNT; i++)
		st.group_tool[i] = toolbar_group_default(i);
	const struct tool_group *cur_g = toolbar_group_of_tool(st.current_tool);
	if (cur_g) st.group_tool[toolbar_group_index(cur_g)] = st.current_tool;
	st.current_color = (inout_color && *inout_color) ? *inout_color : EDIT_DEFAULT_COLOR;
	st.current_width = (inout_width && *inout_width) ? *inout_width : 4;
	st.current_font = ANNO_DEFAULT_FONT;
	st.handle_dragging = -1;
	st.swatch_edit = -1;
	st.hovered_button = -1;
	st.pressed_button = -1;
	st.sel_anno = -1;
	st.anno_drag = ANNO_DRAG_NONE;
	st.n_outs = win ? 1 : s->n_outputs;
	st.outs = calloc(st.n_outs, sizeof *st.outs);
	if (!st.outs) return -1;

	if (win) {
		st.bounds = win->area;
		if (region_window_create(&st, s, win) != 0) {
			region_window_destroy(&st);
			if (st.outs[0].surface) wl_surface_destroy(st.outs[0].surface);
			free(st.outs);
			return -1;
		}
	} else {
		grabit_wl_outputs_bbox(s, &st.bounds);
		st.ui_bounds = st.bounds;
	}

	st.snap_hover = -1;
	st.snap_picked = -1;
	region_keymap_init(&st.keys, cfg);
	gregion_apply_config(&st, cfg, annotate_mode, s, snap_rects, n_snap_rects);

	st.xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!st.xkb_ctx) {
		log_error("xkb_context_new failed");
		if (st.win) {
			region_window_destroy(&st);
			wl_surface_destroy(st.outs[0].surface);
		}
		free(st.outs);
		grabit_wm_windows_free(st.snap_windows, st.n_snap_windows);
		return -1;
	}

	st.undo_timer_fd = annotate_mode
						   ? timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK)
						   : -1;
	st.tooltip_timer_fd = annotate_mode
							  ? timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK)
							  : -1;
	st.nudge_timer_fd = (annotate_mode || st.confirm_mode)
							? timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK)
							: -1;

	gregion_seat_acquire(&st, s);

	if (s->cursor_shape_manager && st.pointer) {
		st.cursor_shape = wp_cursor_shape_manager_v1_get_pointer(
			s->cursor_shape_manager, st.pointer);
	} else if (st.pointer) {
		int32_t max_scale = 1;
		for (size_t i = 0; i < s->n_outputs; i++) {
			if (s->outputs[i]->scale > max_scale) max_scale = s->outputs[i]->scale;
		}
		st.cursor_theme = grabit_cursor_theme_load(s->shm, max_scale);
	}
	if (st.pointer && !st.cursor_shape && !st.cursor_theme) {
		log_warn("region: no cursor theme found; cursor may be invisible");
	} else if (st.cursor_theme) {
		static const char *const cross_names[] = {
			"crosshair",
			"tcross",
			"cross",
			"cell",
			"left_ptr",
			"default",
			"arrow",
			NULL,
		};
		static const char *const text_names[] = {
			"text",
			"xterm",
			"ibeam",
			"left_ptr",
			NULL,
		};
		static const char *const move_names[] = {
			"fleur",
			"move",
			"grabbing",
			"grab",
			"all-scroll",
			"left_ptr",
			NULL,
		};
		static const char *const resize_names[8][4] = {
			{"nw-resize", "top_left_corner", "size_fdiag", NULL},
			{"n-resize", "top_side", "size_ver", NULL},
			{"ne-resize", "top_right_corner", "size_bdiag", NULL},
			{"e-resize", "right_side", "size_hor", NULL},
			{"se-resize", "bottom_right_corner", "size_fdiag", NULL},
			{"s-resize", "bottom_side", "size_ver", NULL},
			{"sw-resize", "bottom_left_corner", "size_bdiag", NULL},
			{"w-resize", "left_side", "size_hor", NULL},
		};
		st.cursor = grabit_cursor_load_first(st.cursor_theme, cross_names);
		st.cursor_text = grabit_cursor_load_first(st.cursor_theme, text_names);
		st.cursor_default = grabit_cursor_load_default(st.cursor_theme);
		st.cursor_move = grabit_cursor_load_first(st.cursor_theme, move_names);
		st.cursor_hand = grabit_cursor_load_hand(st.cursor_theme);
		for (size_t i = 0; i < 8; i++) {
			st.cursor_resize[i] = grabit_cursor_load_first(st.cursor_theme, resize_names[i]);
		}
		if (!st.cursor) log_warn("region: cursor theme has no usable cursor");
		if (st.cursor)
			st.cursor_surface = wl_compositor_create_surface(s->compositor);
	}

	if (!st.win) gregion_create_surfaces(&st, s);

	if (preset && preset->w > 0 && preset->h > 0) {
		st.sel_x = preset->x;
		st.sel_y = preset->y;
		st.sel_w = preset->w;
		st.sel_h = preset->h;
		st.has_selection = true;
		if (annotate_mode) st.region_locked = true;
	}

	while (!st.finished) {
		while (wl_display_prepare_read(s->display) != 0) {
			if (wl_display_dispatch_pending(s->display) < 0) {
				st.cancelled = true;
				goto loop_done;
			}
		}
		if (st.finished) {
			wl_display_cancel_read(s->display);
			break;
		}
		textsel_tick(&st);
		if (wl_display_flush(s->display) < 0 && errno != EAGAIN) {
			wl_display_cancel_read(s->display);
			st.cancelled = true;
			break;
		}

		struct pollfd pfds[4 + TEXTSEL_JOBS];
		pfds[0].fd = wl_display_get_fd(s->display);
		pfds[0].events = POLLIN;
		int nfds = 1;
		int undo_idx = -1, tip_idx = -1, nudge_idx = -1;
		struct grabit_job *jobs[TEXTSEL_JOBS];
		size_t n_jobs = textsel_jobs(&st, jobs);
		int job_idx[TEXTSEL_JOBS];
		if (st.undo_timer_fd >= 0) {
			pfds[nfds].fd = st.undo_timer_fd;
			pfds[nfds].events = POLLIN;
			undo_idx = nfds++;
		}
		if (st.tooltip_timer_fd >= 0) {
			pfds[nfds].fd = st.tooltip_timer_fd;
			pfds[nfds].events = POLLIN;
			tip_idx = nfds++;
		}
		if (st.nudge_timer_fd >= 0) {
			pfds[nfds].fd = st.nudge_timer_fd;
			pfds[nfds].events = POLLIN;
			nudge_idx = nfds++;
		}
		for (size_t j = 0; j < n_jobs; j++) {
			pfds[nfds].fd = jobs[j]->fd;
			pfds[nfds].events = POLLIN;
			job_idx[j] = nfds++;
		}

		if (poll(pfds, (nfds_t)nfds, -1) < 0) {
			wl_display_cancel_read(s->display);
			if (errno == EINTR) continue;
			st.cancelled = true;
			break;
		}

		if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
			wl_display_cancel_read(s->display);
			log_error("region: lost wayland connection");
			st.cancelled = true;
			break;
		}

		if (pfds[0].revents & POLLIN) {
			if (wl_display_read_events(s->display) < 0) {
				st.cancelled = true;
				break;
			}
		} else {
			wl_display_cancel_read(s->display);
		}
		struct rect snap_prev = st.snap_cur;
		if (region_snap_tick(&st)) {
			region_render_request_redraw_rect(&st, snap_prev);
			region_render_request_redraw_rect(&st, st.snap_cur);
		}
		if (wl_display_dispatch_pending(s->display) < 0) {
			st.cancelled = true;
			break;
		}

		if (undo_idx >= 0 && (pfds[undo_idx].revents & POLLIN)) {
			uint64_t expirations = 0;
			ssize_t r = read(st.undo_timer_fd, &expirations, sizeof expirations);
			(void)r;
			if (st.undo_held) {
				region_undo_pop(&st);
				region_render_request_redraw_all(&st);
			}
		}
		if (tip_idx >= 0 && (pfds[tip_idx].revents & POLLIN)) {
			uint64_t expirations = 0;
			ssize_t r = read(st.tooltip_timer_fd, &expirations, sizeof expirations);
			(void)r;
			if (st.hovered_button >= 0 && !st.tooltip_visible) {
				st.tooltip_visible = true;
				region_render_request_redraw_all(&st);
			}
		}
		if (nudge_idx >= 0 && (pfds[nudge_idx].revents & POLLIN)) {
			region_nudge_tick(&st);
		}
		for (size_t j = 0; j < n_jobs; j++) {
			if (jobs[j]->fd >= 0 && pfds[job_idx[j]].revents) textsel_job_ready(&st, jobs[j]);
		}
	}
loop_done:;

	int rc = REGION_SELECT_CANCELLED;
	if (!st.cancelled && st.has_selection) {
		out->x = st.sel_x;
		out->y = st.sel_y;
		out->w = st.sel_w;
		out->h = st.sel_h;
		rc = st.popout ? REGION_SELECT_POPOUT : 0;
	}
	if (inout_color) *inout_color = st.current_color;
	if (inout_width) *inout_width = st.current_width;
	if (inout_tool) *inout_tool = (int32_t)st.current_tool;
	if (out_choices_dirty) *out_choices_dirty = *out_choices_dirty || st.edit_choices_dirty;
	if (out_snap) {
		*out_snap = (struct region_snap){0};
		struct rect sel = region_sel_rect(&st);
		const struct rect *picked = region_snap_window(&st, st.snap_picked);
		if (picked && rect_equal(*picked, sel)) {
			struct wm_window *w = &st.snap_windows[st.snap_picked];
			*out_snap = (struct region_snap){true, w->window_class, w->title};
			w->window_class = w->title = NULL;
		}
	}

	if (annotate_mode && cfg && st.swatches_dirty) persist_swatches(cfg, st.swatches);

	if (annotate_mode && cfg && !st.win && st.tb_moved && st.tb_place == TB_PLACE_TOP) {
		int32_t tx, ty, tw, th;
		const struct grabit_output *to;
		region_toolbar_rect(&st, &to, &tx, &ty, &tw, &th);
		const struct grabit_output *anchor = grabit_wl_output_at(s, tx, ty);
		if (!anchor) anchor = to;
		if (anchor && anchor->name)
			persist_toolbar_pos(cfg, anchor->name, tx - anchor->x, ty - anchor->y);
	}

	gregion_select_teardown(&st, s);

	return rc;
}

int region_select(struct grabit_wl_state *s, struct config *cfg,
				  const struct image *frozen,
				  bool annotate_mode, struct rect *out,
				  struct annotation_list *out_annos,
				  uint32_t *inout_color, int32_t *inout_width,
				  int32_t *inout_tool,
				  bool *out_choices_dirty, struct region_snap *out_snap,
				  const struct rect *preset,
				  const struct rect *snap_rects, size_t n_snap_rects) {
	return region_run(s, cfg, frozen, annotate_mode, out, out_annos, inout_color,
					  inout_width, inout_tool, out_choices_dirty, out_snap, preset,
					  snap_rects, n_snap_rects, NULL);
}

int region_edit_window(struct grabit_wl_state *s, struct config *cfg,
					   const struct region_window_req *req, struct rect *inout_sel,
					   struct annotation_list *annos,
					   uint32_t *inout_color, int32_t *inout_width,
					   int32_t *inout_tool, bool *out_choices_dirty) {
	if (!req || !req->image || !inout_sel || !annos || req->area.w <= 0 || req->area.h <= 0)
		return -1;
	struct rect preset = rect_intersect(*inout_sel, req->area);
	if (preset.w <= 0 || preset.h <= 0) preset = req->area;
	return region_run(s, cfg, req->image, true, inout_sel, annos, inout_color, inout_width,
					  inout_tool, out_choices_dirty, NULL, &preset, NULL, 0, req);
}

void region_snap_free(struct region_snap *snap) {
	if (!snap) return;
	free(snap->window_class);
	free(snap->title);
	*snap = (struct region_snap){0};
}
