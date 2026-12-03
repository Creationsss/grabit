// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/wlr_input_state.h"

#include "region/annotate.h"
#include "region/wlr_state.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>

#define TOOLTIP_DELAY_MS 1000

#include "region/input_state_internal.h"

void region_tooltip_arm(struct ro_state *st) {
	if (st->tooltip_timer_fd < 0) return;
	struct itimerspec it = {
		.it_value = {.tv_sec = TOOLTIP_DELAY_MS / 1000,
					 .tv_nsec = (TOOLTIP_DELAY_MS % 1000) * 1000000L},
	};
	timerfd_settime(st->tooltip_timer_fd, 0, &it, NULL);
}

static void region_tooltip_disarm(struct ro_state *st) {
	if (st->tooltip_timer_fd < 0) return;
	struct itimerspec it = {0};
	timerfd_settime(st->tooltip_timer_fd, 0, &it, NULL);
}

void region_drag_start(struct ro_state *st) {
	st->hovered_button = -1;
	st->tooltip_visible = false;
	region_tooltip_disarm(st);
}

bool region_gesture_active(const struct ro_state *st) {
	return st->drawing || st->slider_dragging || st->moving_region ||
		   st->tb_dragging || st->handle_dragging != HANDLE_NONE ||
		   region_anno_dragging(st);
}

bool region_drag_active(const struct ro_state *st) {
	return region_gesture_active(st) || st->eyedropper_mode || st->color_picker_open ||
		   st->color_picker_dragging || st->color_input_active ||
		   st->picker_group != TB_NONE;
}

void region_drag_abort(struct ro_state *st) {
	if (st->drawing) {
		free(st->pen_points);
		st->pen_points = NULL;
		st->pen_n = st->pen_cap = 0;
		st->drawing = false;
	}
	st->slider_dragging = false;
	st->moving_region = false;
	st->tb_dragging = false;
	st->handle_dragging = HANDLE_NONE;
	if (region_anno_dragging(st) && region_anno_selected(st)) {
		if (st->anno_drag == ANNO_DRAG_MOVE) {
			for (size_t i = 0; i < st->out_annos->n; i++) {
				if (!st->out_annos->items[i].selected && i != (size_t)st->sel_anno)
					continue;
				gist_undo_apply(st, &(struct undo_item){
										.kind = UNDO_ANNO_MOVE,
										.u.move = {.idx = i,
												   .dx = st->anno_last_x - st->anno_press_x,
												   .dy = st->anno_last_y - st->anno_press_y}});
			}
		} else {
			struct undo_item it = {.kind = UNDO_ANNO_GEOM,
								   .u.geom = {.idx = (size_t)st->sel_anno}};
			memcpy(it.u.geom.g, st->anno_geom_snap, sizeof it.u.geom.g);
			gist_undo_apply(st, &it);
		}
	}
	st->anno_drag = ANNO_DRAG_NONE;
	st->eyedropper_mode = false;
	st->color_picker_open = false;
	st->picker_group = TB_NONE;
	st->color_picker_dragging = false;
	st->color_input_active = false;
	st->color_input_len = 0;
	if (st->text_input_active) {
		st->text_input_active = false;
		st->text_len = 0;
		st->text_caret = 0;
	}
	region_undo_commit(st);
	region_undo_disarm(st);
}

bool region_set_hover(struct ro_state *st, int btn) {
	if (btn == st->hovered_button) return false;
	st->hovered_button = btn;
	bool was_visible = st->tooltip_visible;
	st->tooltip_visible = false;
	if (btn >= 0)
		region_tooltip_arm(st);
	else
		region_tooltip_disarm(st);
	return was_visible;
}

int region_snap_hit(const struct ro_state *st, int32_t x, int32_t y) {
	for (size_t i = st->n_snap_windows; i > 0; i--) {
		if (rect_contains(st->snap_windows[i - 1].r, x, y)) return (int)(i - 1);
	}
	return -1;
}

void region_update_selection(struct ro_state *st) {
	if (!st->dragging) {
		st->has_selection = false;
		return;
	}
	int32_t x0 = st->drag_x0, y0 = st->drag_y0;
	int32_t x1 = st->cursor_x, y1 = st->cursor_y;
	if (st->win) {
		const struct rect *b = &st->bounds;
		x0 = i32min(i32max(x0, b->x), b->x + b->w);
		y0 = i32min(i32max(y0, b->y), b->y + b->h);
		x1 = i32min(i32max(x1, b->x), b->x + b->w);
		y1 = i32min(i32max(y1, b->y), b->y + b->h);
	}
	int32_t l = x0 < x1 ? x0 : x1;
	int32_t t = y0 < y1 ? y0 : y1;
	int32_t r = x0 > x1 ? x0 : x1;
	int32_t b = y0 > y1 ? y0 : y1;
	st->sel_x = l;
	st->sel_y = t;
	st->sel_w = r - l;
	st->sel_h = b - t;
	st->has_selection = (st->sel_w > 0 && st->sel_h > 0);
}

bool region_inside_selection(const struct ro_state *st, int32_t x, int32_t y) {
	return rect_contains(region_sel_rect(st),
						 x, y);
}

void region_pen_append(struct ro_state *st, int32_t x, int32_t y) {
	if (st->pen_n >= PEN_POINTS_MAX) return;
	if (st->pen_n == st->pen_cap) {
		size_t cap = st->pen_cap ? st->pen_cap * 2 : 256;
		if (cap > PEN_POINTS_MAX) cap = PEN_POINTS_MAX;
		int32_t *p = realloc(st->pen_points, cap * 2 * sizeof(int32_t));
		if (!p) return;
		st->pen_points = p;
		st->pen_cap = cap;
	}
	st->pen_points[st->pen_n * 2] = x;
	st->pen_points[st->pen_n * 2 + 1] = y;
	st->pen_n++;
}

void region_apply_shape_snap(int tool, bool shift, int32_t x0, int32_t y0,
							 int32_t *x1, int32_t *y1) {
	if (!shift) return;
	if (tool_is_rect_region(tool)) {
		int32_t dx = *x1 - x0, dy = *y1 - y0;
		int32_t adx = dx < 0 ? -dx : dx;
		int32_t ady = dy < 0 ? -dy : dy;
		int32_t side = adx > ady ? adx : ady;
		*x1 = x0 + (dx < 0 ? -side : side);
		*y1 = y0 + (dy < 0 ? -side : side);
	} else if (tool == TOOL_ARROW || tool == TOOL_LINE) {
		double angle = atan2((double)(*y1 - y0), (double)(*x1 - x0));
		double snap = round(angle / (M_PI / 4.0)) * (M_PI / 4.0);
		double dx = *x1 - x0, dy = *y1 - y0;
		double len = sqrt(dx * dx + dy * dy);
		*x1 = x0 + (int32_t)(len * cos(snap));
		*y1 = y0 + (int32_t)(len * sin(snap));
	}
}

bool region_has_selection(const struct ro_state *st) {
	if (!st->out_annos) return false;
	for (size_t i = 0; i < st->out_annos->n; i++)
		if (st->out_annos->items[i].selected) return true;
	return false;
}

static const struct annotation *first_selected(const struct ro_state *st) {
	if (!st->anno_edit_mode || !st->out_annos) return NULL;
	for (size_t i = 0; i < st->out_annos->n; i++)
		if (st->out_annos->items[i].selected) return &st->out_annos->items[i];
	return NULL;
}

uint32_t region_active_color(const struct ro_state *st) {
	const struct annotation *a = first_selected(st);
	return a ? a->color : st->current_color;
}

static bool slider_is_font(const struct ro_state *st, const struct annotation *a) {
	return a ? tool_uses_font(a->tool) : region_tool_uses_font(st);
}

void region_slider_range(const struct ro_state *st, int32_t *lo, int32_t *hi) {
	bool font = slider_is_font(st, first_selected(st));
	*lo = font ? FONT_MIN : WIDTH_MIN;
	*hi = font ? FONT_MAX : WIDTH_MAX;
}

int32_t region_active_slider(const struct ro_state *st, int32_t *lo, int32_t *hi) {
	const struct annotation *a = first_selected(st);
	bool font = slider_is_font(st, a);
	*lo = font ? FONT_MIN : WIDTH_MIN;
	*hi = font ? FONT_MAX : WIDTH_MAX;
	if (!a) return font ? st->current_font : st->current_width;
	return font ? annotation_font_size(a) : annotation_width(a);
}

void region_apply_slider(struct ro_state *st, int32_t value, bool record) {
	const struct annotation *sel = first_selected(st);
	if (sel) {
		bool font_mode = tool_uses_font(sel->tool);
		if (record) region_undo_record_selected_sizes(st, font_mode ? 1 : 0);
		for (size_t i = 0; i < st->out_annos->n; i++) {
			struct annotation *a = &st->out_annos->items[i];
			if (!a->selected || tool_uses_font(a->tool) != font_mode) continue;
			if (font_mode)
				a->font_size = value;
			else
				a->width = value;
			annotation_update_bbox(a);
		}
		st->out_annos->gen++;
		return;
	}
	if (region_tool_uses_font(st)) {
		st->current_font = value;
		return;
	}
	st->current_width = value;
	st->edit_choices_dirty = true;
}

void region_apply_color(struct ro_state *st, uint32_t color, bool record) {
	if (st->color_picker_open && st->swatch_edit >= 0) {
		st->swatches[st->swatch_edit] = color;
		st->swatches_dirty = true;
	} else if (first_selected(st)) {
		if (record) region_undo_group_begin(st);
		for (size_t i = 0; i < st->out_annos->n; i++) {
			if (!st->out_annos->items[i].selected) continue;
			if (record) region_undo_record_anno_color(st, i);
			st->out_annos->items[i].color = color;
		}
		if (record) region_undo_group_end(st);
		st->out_annos->gen++;
		return;
	}
	st->current_color = color;
	st->edit_choices_dirty = true;
}

const struct annotation *region_single_selection(const struct ro_state *st) {
	if (!st->out_annos) return NULL;
	const struct annotation *found = NULL;
	for (size_t i = 0; i < st->out_annos->n; i++) {
		if (!st->out_annos->items[i].selected) continue;
		if (found) return NULL;
		found = &st->out_annos->items[i];
	}
	return found;
}

void region_clear_selection(struct ro_state *st) {
	if (!st->out_annos) return;
	for (size_t i = 0; i < st->out_annos->n; i++)
		st->out_annos->items[i].selected = false;
	st->sel_anno = -1;
}

void region_select_one(struct ro_state *st, size_t idx) {
	if (!st->out_annos || idx >= st->out_annos->n) return;
	region_clear_selection(st);
	st->out_annos->items[idx].selected = true;
	st->sel_anno = (int32_t)idx;
}

void region_select_toggle(struct ro_state *st, size_t idx) {
	if (!st->out_annos || idx >= st->out_annos->n) return;
	bool sel = !st->out_annos->items[idx].selected;
	st->out_annos->items[idx].selected = sel;
	st->sel_anno = sel ? (int32_t)idx : -1;
}

void region_delete_selected(struct ro_state *st) {
	if (!st->out_annos) return;
	region_undo_group_begin(st);
	for (size_t i = st->out_annos->n; i > 0; i--) {
		size_t idx = i - 1;
		if (!st->out_annos->items[idx].selected) continue;
		struct annotation a;
		if (annotation_list_remove_at(st->out_annos, idx, &a))
			region_undo_record_anno_delete(st, idx, &a);
	}
	region_undo_group_end(st);
	st->sel_anno = -1;
}

static void region_annotation_commit(struct ro_state *st, struct annotation *a) {
	if (annotation_list_push(st->out_annos, a) != 0)
		annotation_free(a);
	else
		gist_undo_record_anno(st);
}

void region_commit_drawing(struct ro_state *st) {
	struct annotation a = {0};
	a.tool = st->current_tool;
	a.color = st->current_color;
	a.width = st->current_width;
	a.font_size = ANNO_DEFAULT_FONT;
	a.style = st->current_style;
	a.smooth = st->current_smooth;

	if (tool_uses_points(st->current_tool)) {
		if (st->pen_n == 0) {
			st->drawing = false;
			return;
		}
		a.points = st->pen_points;
		a.n_points = st->pen_n;
		st->pen_points = NULL;
		st->pen_n = st->pen_cap = 0;
	} else {
		int32_t x1 = st->cursor_x;
		int32_t y1 = st->cursor_y;
		region_apply_shape_snap(st->current_tool, st->shift_held,
								st->draw_x0, st->draw_y0, &x1, &y1);
		a.x0 = st->draw_x0;
		a.y0 = st->draw_y0;
		a.x1 = x1;
		a.y1 = y1;
	}

	region_annotation_commit(st, &a);
	st->drawing = false;
}

void region_commit_text(struct ro_state *st) {
	if (!st->text_input_active || st->text_len == 0) {
		st->text_input_active = false;
		st->text_len = 0;
		st->text_caret = 0;
		return;
	}
	struct annotation a = {0};
	a.tool = st->text_tool;
	a.color = st->current_color;
	a.font_size = st->current_font;
	a.x0 = st->text_x;
	a.y0 = st->text_y;
	a.x1 = st->text_ax;
	a.y1 = st->text_ay;
	st->text_buf[st->text_len] = '\0';
	a.text = strdup(st->text_buf);
	if (!a.text)
		annotation_free(&a);
	else
		region_annotation_commit(st, &a);
	st->text_input_active = false;
	st->text_len = 0;
	st->text_caret = 0;
}

void region_place_counter(struct ro_state *st) {
	if (!st->out_annos) return;
	int n = 0;
	for (size_t i = 0; i < st->out_annos->n; i++)
		if (st->out_annos->items[i].tool == TOOL_COUNTER) n++;
	char buf[16];
	snprintf(buf, sizeof buf, "%d", n + 1);
	struct annotation a = {0};
	a.tool = TOOL_COUNTER;
	a.color = st->current_color;
	a.font_size = st->current_font;
	a.x0 = st->cursor_x;
	a.y0 = st->cursor_y;
	a.text = strdup(buf);
	if (!a.text)
		annotation_free(&a);
	else
		region_annotation_commit(st, &a);
}
