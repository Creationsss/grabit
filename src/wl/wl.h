// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_WL_H
#define GRABIT_WL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <wayland-client.h>

#include "util/rect.h"
#include "wl/color.h"

#define GRABIT_WL_SEAT_VERSION 4
_Static_assert(GRABIT_WL_SEAT_VERSION < 5,
			   "wl_pointer v5 adds frame/axis_source/axis_stop/axis_discrete");
_Static_assert(GRABIT_WL_SEAT_VERSION < 6, "wl_touch v6 adds shape/orientation");

struct zwlr_screencopy_manager_v1;
struct zwlr_data_control_manager_v1;
struct ext_data_control_manager_v1;
struct zwlr_layer_shell_v1;
struct xdg_wm_base;
struct zxdg_output_manager_v1;
struct zxdg_output_v1;
struct ext_image_copy_capture_manager_v1;
struct ext_output_image_capture_source_manager_v1;
struct wl_compositor;

struct grabit_wl_state;

struct grabit_output {
	struct grabit_wl_state *state;
	struct wl_output *wl_output;
	struct zxdg_output_v1 *xdg_output;
	uint32_t global_name;
	bool dead;
	char *name;
	int32_t x, y;
	int32_t width, height;
	int32_t logical_width, logical_height;
	int32_t scale;
	int32_t transform;
	struct grabit_colorimetry color;
	bool have_color;
};

static inline int32_t grabit_output_scale(const struct grabit_output *go) {
	return go->scale > 0 ? go->scale : 1;
}

double grabit_output_pixel_ratio(const struct grabit_output *o);
void grabit_output_region_pixels(const struct grabit_output *o, int32_t w, int32_t h,
								 int32_t *out_w, int32_t *out_h);

struct grabit_wl_state {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct wl_seat *seat;
	uint32_t seat_caps;
	struct wl_compositor *compositor;

	struct zwlr_screencopy_manager_v1 *screencopy_manager;
	struct zwlr_data_control_manager_v1 *data_control_manager;
	struct ext_data_control_manager_v1 *ext_data_control_manager;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct xdg_wm_base *wm_base;
	struct wl_data_device_manager *data_device_manager;
	struct zxdg_output_manager_v1 *xdg_output_manager;
	struct wp_viewporter *viewporter;
	struct wp_fractional_scale_manager_v1 *fractional_scale_manager;
	struct wp_cursor_shape_manager_v1 *cursor_shape_manager;
	struct ext_image_copy_capture_manager_v1 *ext_copy_manager;
	struct ext_output_image_capture_source_manager_v1 *ext_source_manager;
	struct wp_color_manager_v1 *color_manager;
	uint32_t toplevel_manager_name;
	uint32_t toplevel_manager_version;
	uint32_t screencast_name;
	uint32_t screencast_version;

	struct grabit_output **outputs;
	size_t n_outputs;
	size_t cap_outputs;
	uint32_t outputs_serial;
};

int grabit_wl_init(struct grabit_wl_state *s);
int grabit_wl_probe(struct grabit_wl_state *s);
int grabit_wl_pump(struct grabit_wl_state *s, int timeout_ms);
int grabit_wl_pump_fd(struct grabit_wl_state *s, int timeout_ms, int fd, bool *fd_ready);
void grabit_wl_finish(struct grabit_wl_state *s);

struct zwlr_layer_surface_v1_listener;
struct zwlr_layer_surface_v1;
static inline void grabit_wl_layer_closed_noop(void *data, struct zwlr_layer_surface_v1 *ls) {
	(void)data;
	(void)ls;
}
struct zwlr_layer_surface_v1 *grabit_wl_layer(
	struct grabit_wl_state *s, struct wl_surface *surface, struct wl_output *output,
	const char *ns, uint32_t anchor, uint32_t w, uint32_t h, uint32_t kb_interactivity,
	const struct zwlr_layer_surface_v1_listener *listener, void *data);
struct zwlr_layer_surface_v1 *grabit_wl_layer_fullscreen(
	struct grabit_wl_state *s, struct wl_surface *surface,
	struct wl_output *output, const char *ns, uint32_t kb_interactivity,
	const struct zwlr_layer_surface_v1_listener *listener, void *data);

struct grabit_output *grabit_wl_primary_output(struct grabit_wl_state *s);
int32_t grabit_wl_max_scale(const struct grabit_wl_state *s);
struct grabit_output *grabit_wl_output_at(struct grabit_wl_state *s, int32_t x, int32_t y);
struct grabit_output *grabit_wl_output_by_name(struct grabit_wl_state *s, const char *name);

void grabit_output_rect(const struct grabit_output *o, struct rect *r);
void grabit_wl_outputs_bbox(struct grabit_wl_state *s, struct rect *out);
void grabit_wl_monitor_rects(struct grabit_wl_state *s, struct rect **out, size_t *n_out);
int grabit_wl_fullscreen_plan(struct grabit_wl_state *s, const char *spec, struct rect *out);

bool grabit_output_rect_intersect(const struct grabit_output *o, const struct rect *r,
								  int32_t *out_x, int32_t *out_y,
								  int32_t *out_w, int32_t *out_h);
bool grabit_output_overlaps(const struct grabit_output *o, struct rect r);

struct wl_surface;
void grabit_wl_clear_input_region(struct wl_compositor *c, struct wl_surface *s);
void grabit_wl_region_add_rounded(struct wl_region *reg, int32_t x, int32_t y,
								  int32_t w, int32_t h, int32_t r);

struct wl_callback;
void grabit_wl_callback_drop(struct wl_callback **cb);

#endif
