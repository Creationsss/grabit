// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "wl/wl.h"

#include "util/log.h"
#include "wl/internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>

#include "color-management-v1-client-protocol.h"
#include "cursor-shape-v1-client-protocol.h"
#include "ext-data-control-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-data-control-unstable-v1-client-protocol.h"
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include "zkde-screencast-unstable-v1-client-protocol.h"

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
	(void)seat;
	struct grabit_wl_state *s = data;
	s->seat_caps = caps;
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
	(void)data;
	(void)seat;
	(void)name;
}

static const struct wl_seat_listener seat_listener_g = {
	.capabilities = seat_capabilities,
	.name = seat_name,
};

static void wm_base_ping(void *data, struct xdg_wm_base *base, uint32_t serial) {
	(void)data;
	xdg_wm_base_pong(base, serial);
}

static const struct xdg_wm_base_listener wm_base_listener_g = {
	.ping = wm_base_ping,
};

#define BIND(iface, field, min, max) {&iface, offsetof(struct grabit_wl_state, field), min, max}

static const struct {
	const struct wl_interface *iface;
	size_t off;
	uint32_t min, max;
} BINDS[] = {
	BIND(wl_shm_interface, shm, 1, 1),
	BIND(wl_compositor_interface, compositor, 1, 4),
	BIND(wl_data_device_manager_interface, data_device_manager, 1, 3),
	BIND(zwlr_screencopy_manager_v1_interface, screencopy_manager, 3, 3),
	BIND(ext_image_copy_capture_manager_v1_interface, ext_copy_manager, 1, 1),
	BIND(wp_color_manager_v1_interface, color_manager, 1, 2),
	BIND(ext_output_image_capture_source_manager_v1_interface, ext_source_manager, 1, 1),
	BIND(ext_data_control_manager_v1_interface, ext_data_control_manager, 1, 1),
	BIND(zwlr_data_control_manager_v1_interface, data_control_manager, 1, 2),
	BIND(zwlr_layer_shell_v1_interface, layer_shell, 1, 4),
	BIND(zxdg_output_manager_v1_interface, xdg_output_manager, 1, 3),
	BIND(wp_viewporter_interface, viewporter, 1, 1),
	BIND(wp_fractional_scale_manager_v1_interface, fractional_scale_manager, 1, 1),
	BIND(wp_cursor_shape_manager_v1_interface, cursor_shape_manager, 1, 1),
};

static void registry_global(void *data, struct wl_registry *reg, uint32_t name,
							const char *interface, uint32_t version) {
	struct grabit_wl_state *s = data;

	for (size_t i = 0; i < sizeof BINDS / sizeof BINDS[0]; i++) {
		if (strcmp(interface, BINDS[i].iface->name) != 0) continue;
		if (version < BINDS[i].min) return;
		void *proxy = wl_registry_bind(reg, name, BINDS[i].iface,
									   version > BINDS[i].max ? BINDS[i].max : version);
		memcpy((char *)s + BINDS[i].off, &proxy, sizeof proxy);
		return;
	}

	if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
		uint32_t v = version > 3 ? 3 : version;
		s->wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, v);
		xdg_wm_base_add_listener(s->wm_base, &wm_base_listener_g, s);
		return;
	}

	if (strcmp(interface, wl_seat_interface.name) == 0) {
		if (s->seat) return;
		uint32_t v = version > GRABIT_WL_SEAT_VERSION ? GRABIT_WL_SEAT_VERSION : version;
		s->seat = wl_registry_bind(reg, name, &wl_seat_interface, v);
		wl_seat_add_listener(s->seat, &seat_listener_g, s);
		return;
	}

	if (strcmp(interface, wl_output_interface.name) == 0) {
		struct grabit_output *o = calloc(1, sizeof *o);
		if (!o) {
			log_warn("wl: oom allocating output %u; skipping", name);
			return;
		}
		o->state = s;
		o->scale = 1;
		o->global_name = name;
		uint32_t v = version > 4 ? 4 : version;
		o->wl_output = wl_registry_bind(reg, name, &wl_output_interface, v);
		wl_output_add_listener(o->wl_output, &grabit_wl_output_listener, o);
		if (gwl_outputs_push(s, o) != 0) {
			wl_output_destroy(o->wl_output);
			free(o);
			return;
		}
		gwl_output_attach_xdg(s, o);
		return;
	}

	if (strcmp(interface, zkde_screencast_unstable_v1_interface.name) == 0) {
		s->screencast_name = name;
		s->screencast_version = version > 6 ? 6 : version;
	} else if (strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
		s->toplevel_manager_name = name;
		s->toplevel_manager_version = version > 3 ? 3 : version;
	}
}

static void registry_global_remove(void *data, struct wl_registry *reg, uint32_t name) {
	(void)reg;
	struct grabit_wl_state *s = data;
	for (size_t i = 0; i < s->n_outputs; i++) {
		struct grabit_output *o = s->outputs[i];
		if (o->dead || o->global_name != name) continue;
		o->dead = true;
		log_warn("wl: output %s removed mid-session", o->name ? o->name : "?");
		if (o->xdg_output) {
			zxdg_output_v1_destroy(o->xdg_output);
			o->xdg_output = NULL;
		}
		if (o->wl_output) {
			wl_output_destroy(o->wl_output);
			o->wl_output = NULL;
		}
		s->outputs_serial++;
		return;
	}
}

const struct wl_registry_listener grabit_wl_registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};
