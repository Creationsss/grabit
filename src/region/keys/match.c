// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/keys/keybinds.h"

#include "wl/xkb.h"

#include "region/keys/keybinds_internal.h"

static bool list_has_key(const struct keybind_list *list, xkb_keysym_t sym,
						 uint8_t mods) {
	xkb_keysym_t ns = gkb_norm_sym(sym);
	for (uint8_t i = 0; i < list->n; i++) {
		const struct keybind *b = &list->items[i];
		if (!b->is_button && b->sym == ns && gkb_mods_match(b->mods, mods))
			return true;
	}
	return false;
}

static void first_key(const struct keybind_list *list, char *out, size_t n) {
	out[0] = '\0';
	for (uint8_t i = 0; i < list->n; i++) {
		if (list->items[i].is_button) continue;
		region_keybind_format(&list->items[i], out, n);
		return;
	}
}

void region_keybind_first(const struct region_keymap *km, enum region_action act,
						  char *out, size_t n) {
	out[0] = '\0';
	if (act >= KA_COUNT) return;
	first_key(&km->actions[act], out, n);
}

void region_keybind_first_tool(const struct region_keymap *km, int tool, char *out,
							   size_t n) {
	out[0] = '\0';
	if (tool < 0 || tool >= TOOL_COUNT) return;
	first_key(&km->tools[tool], out, n);
}

bool region_key_action(const struct region_keymap *km, enum region_action act,
					   xkb_keysym_t sym, uint8_t mods) {
	if (act >= KA_COUNT) return false;
	return list_has_key(&km->actions[act], sym, mods);
}

bool region_action_matches_sym(const struct region_keymap *km, enum region_action act,
							   xkb_keysym_t sym) {
	if (act >= KA_COUNT) return false;
	xkb_keysym_t ns = gkb_norm_sym(sym);
	const struct keybind_list *list = &km->actions[act];
	for (uint8_t i = 0; i < list->n; i++)
		if (!list->items[i].is_button && list->items[i].sym == ns) return true;
	return false;
}

bool region_button_action(const struct region_keymap *km, enum region_action act,
						  uint32_t button) {
	if (act >= KA_COUNT) return false;
	const struct keybind_list *list = &km->actions[act];
	for (uint8_t i = 0; i < list->n; i++)
		if (list->items[i].is_button && list->items[i].button == button) return true;
	return false;
}

int32_t region_key_tool(const struct region_keymap *km, xkb_keysym_t sym,
						uint8_t mods) {
	for (int t = 0; t < TOOL_COUNT; t++)
		if (list_has_key(&km->tools[t], sym, mods)) return t;
	return -1;
}
