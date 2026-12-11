// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_UI_SETTINGS_TYPES_H
#define GRABIT_UI_SETTINGS_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <sys/types.h>

#include <cairo/cairo.h>

#include "config/config.h"
#include "ui/text.h"

#define SET_NONE ((size_t)-1)
#define SET_SIDE_SEARCH ((size_t)-2)
#define SET_SIDE_CLEAR ((size_t)-3)
#define SET_POPUP_PAD_HIT ((size_t)-4)
#define SET_MAX_PAGES 16

#define SET_SIDEBAR_MIN 160
#define SET_SIDEBAR_MAX 220
#define SET_SIDE_ROW_H 32
#define SET_PAD 10
#define SET_SEARCH_H 30
#define SET_SIDE_LIST_Y (SET_PAD * 2 + SET_SEARCH_H)

#define SET_BODY_PAD 24
#define SET_TITLE_Y 18
#define SET_ROW_PAD 12
#define SET_SECTION_H 34
#define SET_CTRL_H 30
#define SET_BTN_W 30
#define SET_GAP 4
#define SET_LABEL_SIZE 13.5
#define SET_HINT_SIZE 11.5
#define SET_HINT_LINE 15.0
#define SET_HINT_MAX_LINES 3
#define SET_POPUP_ITEM_H 28
#define SET_POPUP_MAX_ITEMS 10
#define SET_MENU_W 200
#define SET_POPUP_FILTER_H 36
#define SET_ICON_PX 18
#define SET_ICON_CACHE 48
#define SET_TIP_DELAY_MS 600
#define SET_TOAST_MS 2500
#define SET_UNDO_TOAST_MS 5000
#define SET_HISTORY 50
#define SET_RESET_W 26
#define SET_JOB_POLL_MS 200
#define SET_ROW_BTN_W 84

enum set_part {
	SP_NONE,
	SP_ROW,
	SP_CONTROL,
	SP_LABEL,
	SP_MINUS,
	SP_PLUS,
	SP_AUX,
	SP_RESET,
	SP_ALT,
	SP_ALT2,
};

enum set_aux {
	AUX_NONE,
	AUX_EYE,
	AUX_RECORD,
	AUX_SWATCH,
};

enum set_popup {
	POPUP_NONE,
	POPUP_SELECT,
	POPUP_MENU,
	POPUP_ACTIONS,
};

#define SET_MAX_ACTIONS 8
#define SET_HIST_SHOWN 200

enum set_menu_item {
	MENU_RESET,
	MENU_COPY_KEY,
	MENU_COUNT,
};

enum set_area {
	AREA_SIDEBAR,
	AREA_SEARCH,
	AREA_BODY,
};

struct settings_state;
struct set_row;

#define SET_ALT_BTNS 2
#define SET_UPDATE_ALL "Update all"

typedef void (*set_row_action)(struct settings_state *st, struct set_row *r);
typedef void (*set_toast_action)(struct settings_state *st, const char *arg);

struct set_custom {
	double (*height)(struct settings_state *st, struct set_row *r);
	void (*draw)(struct settings_state *st, cairo_t *cr, struct set_row *r, bool focused);
	void (*press)(struct settings_state *st, struct set_row *r, double bx, double by,
				  uint32_t button);
	int (*motion)(struct settings_state *st, struct set_row *r, double bx, double by);
	bool (*key)(struct settings_state *st, struct set_row *r, xkb_keysym_t sym, uint8_t mods);
	bool (*typing)(const struct settings_state *st);
	void (*overlay)(struct settings_state *st, cairo_t *cr, struct set_row *r);
	bool (*capture)(struct settings_state *st, struct set_row *r, double bx, double by);
	void (*drop)(struct settings_state *st, struct set_row *r, const char *uri_list);
	void (*paste)(struct settings_state *st, struct set_row *r);
};

struct set_row {
	const char *key;
	char label[64];
	const char *hint;
	struct config_key_info info;
	char **choices;
	size_t n_choices;
	const char *const *choice_labels;
	size_t choices_cap;
	const char *empty_label;
	const char *page;
	const char *section;
	bool section_head;
	const struct set_dep *dep;
	enum set_aux aux;
	bool reveal;
	bool no_config;
	const char *button;
	set_row_action action;
	struct {
		const char *label;
		set_row_action action;
	} alt[SET_ALT_BTNS];
	bool (*submit)(struct settings_state *st, const char *value);
	char *owned_key;
	char *owned_hint;
	bool icons_loaded;
	bool grid;
	const struct set_custom *custom;
	bool scratch;
	const char *once;
	char *once_value;
	char error[256];
	char note[160];
	size_t note_more;
	double y;
	double h;
};

struct set_dep {
	const char *key;
	const char *needs;
	const char *values;
	const char *reason;
};

struct set_drop_hint {
	const char *title;
	const char *sub;
	const char *refused;
};

struct set_page {
	const char *title;
	const char *note;
	const struct set_drop_hint *drop;
	bool bottom;
	struct set_row **rows;
	size_t n;
	size_t cap;
};

struct set_rect {
	double x;
	double y;
	double w;
	double h;
};

enum set_icons_state {
	ICONS_IDLE,
	ICONS_SCANNING,
	ICONS_READY,
};

struct set_icon_slot {
	const char *name;
	int px;
	cairo_surface_t *surface;
};

struct set_list {
	set_row_action action;
	set_row_action alt[SET_ALT_BTNS];
	const char *prefix;
	const char *suffix;
	const char *section;
	const char *button;
	const char *unreadable;
	void (*describe)(struct settings_state *st, struct set_row *r, const char *name);
};

struct set_plugin_jobs {
	bool install;
	pid_t pid;
	char **names;
	size_t n;
	size_t next;
	size_t failed;
	const char *failed_name;
};

#define SET_DIALOG_BTNS 3

struct set_dialog_btn {
	const char *label;
	bool danger;
	set_toast_action fn;
	struct set_rect rect;
};

struct set_dialog {
	bool open;
	char title[96];
	char text[256];
	char *arg;
	struct set_dialog_btn btn[SET_DIALOG_BTNS];
	size_t n_btn;
	const char *check_label;
	bool check_on;
	const char *check_key;
	struct set_rect check_rect;
	size_t hover;
	size_t press;
	size_t focus;
};

struct set_change {
	struct set_row *row;
	char *before;
	char *after;
	char *sxcu;
	bool chain;
};

#endif
