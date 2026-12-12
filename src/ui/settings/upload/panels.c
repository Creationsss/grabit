// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "ui/settings/upload/queue.h"

#include "ui/cairo_util.h"
#include "ui/settings/grid/grid.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "util/util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static double kbd(cairo_t *cr, double x, double y, const char *key) {
	double w = ui_text_width(cr, key, 11, CAIRO_FONT_WEIGHT_BOLD) + 12;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.08);
	ui_fill_rect(cr, x, y, w, 20, 4);
	cairo_set_source_rgba(cr, GUI_C_INK, 0.22);
	ui_stroke_rect(cr, x, y, w, 20, 4, 1);
	ui_draw_text_fit(cr, x + 6, y + 2, w, key, 11, CAIRO_FONT_WEIGHT_BOLD, 0.85);
	return w;
}

void upq_draw_zone(struct settings_state *st, cairo_t *cr, const struct upq_layout *l,
				   bool focused) {
	struct set_upq *q = st->upq;
	struct set_rect z = l->zone;
	double rad = grabit_ui_radius(GUI_R_PANEL);
	bool drag = st->drag_over, hot = q->hover == UH_ZONE || drag;
	cairo_set_source_rgba(cr, GUI_C_INK, hot ? 0.06 : 0.03);
	if (drag) grabit_ui_accent(cr, 0.1);
	ui_fill_rect(cr, z.x, z.y, z.w, z.h, rad);
	cairo_save(cr);
	double dash[] = {8, 6};
	cairo_set_dash(cr, dash, 2, 0);
	cairo_set_line_width(cr, 1.5);
	if (drag)
		grabit_ui_accent(cr, 0.9);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, hot ? 0.4 : 0.25);
	grabit_cairo_rect_r_inset(cr, z.x, z.y, z.w, z.h, rad, 1.5);
	cairo_stroke(cr);
	cairo_restore(cr);

	const char *title = "Drag files here or click to type a path";
	const char *desc = "Add as many files as you like, they show up below to review before "
					   "uploading.";
	double tw = ui_text_width(cr, title, 19, CAIRO_FONT_WEIGHT_NORMAL);
	double dw = ui_text_width(cr, desc, 13, CAIRO_FONT_WEIGHT_NORMAL);
	double block = tw > dw ? tw : dw, icon = 52, gap = 28;
	double avail = z.w - 48 - icon - gap;
	if (block > avail) block = avail;
	double gx = z.x + (z.w - (icon + gap + block)) / 2;
	double area = l->field.w > 0 ? z.h - 60 : z.h;
	double cy = z.y + area / 2;
	if (drag)
		grabit_ui_accent(cr, 1.0);
	else
		cairo_set_source_rgba(cr, GUI_C_TEXT, 0.85);
	if (drag)
		upq_upload_icon(cr, gx + icon / 2, cy, icon);
	else
		upq_files_icon(cr, gx + icon / 2, cy, icon);
	double tx = gx + icon + gap;
	ui_draw_text_fit(cr, tx, cy - 38, block, drag ? "Drop to add these files" : title, 19,
					 CAIRO_FONT_WEIGHT_NORMAL, 0.95);
	double kx = tx, ky = cy - 6;
	ui_draw_text_fit(cr, kx, ky + 1, 40, "Or", 13, CAIRO_FONT_WEIGHT_NORMAL, 0.85);
	kx += ui_text_width(cr, "Or ", 13, CAIRO_FONT_WEIGHT_NORMAL) + 2;
	kx += kbd(cr, kx, ky, "Ctrl") + 5;
	ui_draw_text_fit(cr, kx, ky + 1, 20, "+", 13, CAIRO_FONT_WEIGHT_NORMAL, 0.85);
	kx += ui_text_width(cr, "+", 13, CAIRO_FONT_WEIGHT_NORMAL) + 5;
	kx += kbd(cr, kx, ky, "V") + 6;
	ui_draw_text_fit(cr, kx, ky + 1, tx + block - kx, "to paste copied files or paths", 13,
					 CAIRO_FONT_WEIGHT_NORMAL, 0.85);
	ui_draw_text_fit(cr, tx, cy + 22, block, desc, 13, CAIRO_FONT_WEIGHT_NORMAL, 0.5);
	if (l->field.w > 0)
		ui_text_draw(cr, focused && q->typing ? &q->input : NULL, l->field.x, l->field.y, l->field.w,
					 l->field.h, 0, false, q->input.buf, "~/Pictures/screenshot.png, then Enter");
}

static void human_time(double secs, char *out, size_t n) {
	if (secs < 60)
		snprintf(out, n, "%.0fs", secs < 1 ? 1 : secs);
	else if (secs < 3600)
		snprintf(out, n, "%.0fm %.0fs", floor(secs / 60), fmod(secs, 60));
	else
		snprintf(out, n, "%.0fh %.0fm", floor(secs / 3600), fmod(secs / 60, 60));
}

void upq_draw_progress(struct settings_state *st, cairo_t *cr, const struct upq_layout *l) {
	struct set_upq *q = st->upq;
	struct set_rect b = l->bar;
	double p = upq_progress(q), rad = b.h / 2;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.1);
	ui_fill_rect(cr, b.x, b.y, b.w, b.h, rad);
	if (p > 0) {
		double fw = b.w * p < b.h ? b.h : b.w * p;
		grabit_ui_accent(cr, 1.0);
		ui_fill_rect(cr, b.x, b.y, fw, b.h, rad);
		char pct[16];
		snprintf(pct, sizeof pct, "%.0f%%", floor(p * 100));
		double pw = ui_text_width(cr, pct, 11.5, CAIRO_FONT_WEIGHT_BOLD);
		if (fw > pw + 16)
			ui_draw_text_fit_rgba(cr, b.x + fw / 2 - pw / 2, b.y + 4, pw + 2, pct, 11.5,
								  CAIRO_FONT_WEIGHT_BOLD, 1, 1, 1, 1);
	}
	struct set_rect in = l->info;
	cairo_set_source_rgba(cr, GUI_C_INK, 0.14);
	ui_stroke_rect(cr, in.x, in.y, in.w, in.h, grabit_ui_radius(GUI_R_BTN), 1);
	char text[256], spd[32], left[32];
	const char *name = q->cur < q->n ? grabit_basename(q->files[q->cur].path) : "";
	size_t all = q->done + q->failed;
	for (size_t i = 0; i < q->n; i++)
		all += q->files[i].state == UQ_WAIT || q->files[i].state == UQ_UPLOADING;
	if (upq_finalizing(q)) {
		snprintf(text, sizeof text, "Finalizing %s (%zu of %zu)\xe2\x80\xa6", name,
				 q->done + q->failed + 1, all);
		double w = ui_text_width(cr, text, 12.5, CAIRO_FONT_WEIGHT_BOLD);
		ui_draw_text_fit_rgba(cr, in.x + (in.w - w) / 2, in.y + 9, in.w, text, 12.5,
							  CAIRO_FONT_WEIGHT_BOLD, GUI_C_WARNING, 1);
		return;
	}
	if (q->speed > 1) {
		grid_size_text((int64_t)q->speed, spd, sizeof spd);
		double rest = (double)(q->batch_total - q->batch_sent - q->cur_sent) / q->speed;
		human_time(rest < 0 ? 0 : rest, left, sizeof left);
		snprintf(text, sizeof text, "%s/s, %s remaining \xc2\xb7 %s (%zu of %zu)", spd, left, name,
				 q->done + q->failed + 1, all);
	} else {
		snprintf(text, sizeof text, "Uploading %s (%zu of %zu)\xe2\x80\xa6", name,
				 q->done + q->failed + 1, all);
	}
	grid_centered(cr, in.x, in.y + in.h / 2, in.w, text, 12.5, 0.8);
}

void upq_draw_card(struct settings_state *st, cairo_t *cr, const struct upq_layout *l,
				   size_t i) {
	struct set_upq *q = st->upq;
	const struct upq_file *f = &q->files[i];
	struct set_rect c = upq_card(l, i);
	double rad = grabit_ui_radius(GUI_R_PANEL);
	bool hot = q->hover == UH_CARD + i || q->pop == i;
	bool busy = upq_busy(q), cur = f->state == UQ_UPLOADING;
	cairo_set_source_rgba(cr, GUI_C_INK, hot ? 0.07 : 0.035);
	ui_fill_rect(cr, c.x, c.y, c.w, c.h, rad);
	cairo_set_line_width(cr, 1);
	if (cur)
		grabit_ui_accent(cr, 0.9);
	else if (f->state == UQ_FAILED)
		cairo_set_source_rgba(cr, GUI_C_ERROR, 0.8);
	else
		cairo_set_source_rgba(cr, GUI_C_INK, hot ? 0.24 : 0.14);
	grabit_cairo_rect_r_inset(cr, c.x, c.y, c.w, c.h, rad, 1);
	cairo_stroke(cr);
	double icon = 40, gap = 18, maxw = c.w - 32 - icon - gap;
	char shown[256];
	snprintf(shown, sizeof shown, "%s", grabit_basename(f->path));
	shown[grabit_utf8_valid_prefix(shown, strlen(shown))] = '\0';
	ui_text_ellipsize(cr, shown, 13.5, CAIRO_FONT_WEIGHT_NORMAL, maxw);
	ui_set_mono_font(cr, 13.5, CAIRO_FONT_WEIGHT_NORMAL);
	cairo_text_extents_t ext;
	cairo_text_extents(cr, shown, &ext);
	double nw = ext.x_advance < maxw ? ext.x_advance : maxw;
	double gx = c.x + (c.w - (icon + gap + nw)) / 2, cy = c.y + c.h / 2;
	cairo_set_source_rgba(cr, GUI_C_TEXT, 0.85);
	upq_file_upload_icon(cr, gx + icon / 2, cy, icon);
	cairo_set_source_rgba(cr, GUI_C_TEXT, 0.95);
	cairo_move_to(cr, gx + icon + gap, cy + 5);
	cairo_show_text(cr, shown);
	if (busy && !cur) {
		cairo_set_source_rgba(cr, GUI_C_SHADE, 0.2);
		ui_fill_rect(cr, c.x, c.y, c.w, c.h, rad);
	}
	if (f->state == UQ_FAILED || f->state == UQ_DONE) {
		const char *tag = f->state == UQ_DONE ? "uploaded" : "failed";
		static const double DONE[] = {GUI_C_ACCENT}, FAILED[] = {GUI_C_ERROR};
		const double *rgb = f->state == UQ_DONE ? DONE : FAILED;
		double tw = ui_text_width(cr, tag, 10.5, CAIRO_FONT_WEIGHT_BOLD);
		ui_draw_text_fit_rgba(cr, c.x + c.w - tw - 10, c.y + 6, tw + 2, tag, 10.5,
							  CAIRO_FONT_WEIGHT_BOLD, rgb[0], rgb[1], rgb[2], 1);
	}
}
