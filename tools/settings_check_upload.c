// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "settings_check.h"

#include "config/config.h"
#include "ui/settings/events.h"
#include "ui/settings/upload/queue.h"
#include "util/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cairo/cairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

void sc_check_upload_page(void) {
	sc_open_settings("service = \"zipline\"\n[services.zipline.headers]\n\"x-zipline-max-views\" = \"5\"\n");
	struct set_row *mv = set_find_row(&sc_st, "upload once services.zipline.headers.x-zipline-max-views");
	struct set_row *nest = set_find_row(&sc_st, "upload once services.nest.folder");
	struct set_row *svc = set_find_row(&sc_st, "grabit -f <file> --<service>");
	struct set_row *file = set_find_row(&sc_st, "grabit -f <file>");
	sc_check(mv && nest && svc && file, "the Upload page should have its file, service and option rows");
	if (!mv || !nest || !svc || !file) {
		settings_state_close(&sc_st);
		return;
	}
	sc_check(strcmp(mv->page, "Upload") == 0 && sc_st.pages[sc_st.upload_page].bottom, "the upload options should sit on the Upload tab");
	sc_check(strcmp(set_effective(&sc_st, mv), "5") == 0 && !set_is_custom(&sc_st, mv),
			 "an upload option should start at the saved setting");
	struct set_row *hdr = set_find_row(&sc_st, "services.zipline.headers.x-zipline-max-views");
	sc_check(hdr && strcmp(hdr->page, "Uploads") == 0 && strcmp(set_effective(&sc_st, hdr), "5") == 0,
			 "a zipline header in config.toml should show on the Uploads page");
	struct set_row *fmt = set_find_row(&sc_st, "services.zipline.headers.x-zipline-format");
	sc_check(fmt && fmt->info.kind == CFG_KIND_ENUM, "the zipline name format should be a dropdown");
	set_apply(&sc_st, mv, "10");
	sc_check(strcmp(set_effective(&sc_st, mv), "10") == 0 && set_is_custom(&sc_st, mv), "an upload option should take a new value");
	struct config saved = {0};
	config_load(&saved);
	const char *kept = config_get(&saved, "services.zipline.headers.x-zipline-max-views");
	sc_check(kept && strcmp(kept, "5") == 0, "an upload option must not change config.toml");
	config_free(&saved);
	log_mute(true);
	set_apply(&sc_st, mv, "abc");
	log_mute(false);
	sc_check(mv->error[0] && strcmp(set_effective(&sc_st, mv), "10") == 0, "a bad upload option should be refused");
	sc_check(!set_inactive_reason(&sc_st, mv) && set_inactive_reason(&sc_st, nest),
			 "with zipline picked, the nest folder should be inactive");
	set_apply(&sc_st, svc, "nest");
	sc_check(set_inactive_reason(&sc_st, mv) && !set_inactive_reason(&sc_st, nest),
			 "picking nest for this upload should switch which options apply");
	sc_check(strcmp(config_get(&sc_st.cfg, "service"), "zipline") == 0, "picking a service for this upload should keep the default");
	set_apply(&sc_st, svc, "zipline");
	sc_check(file->custom != NULL && sc_st.pages[sc_st.upload_page].n == 1,
			 "the Upload page should open with just the drop zone, options folded away");
	sc_st.page = sc_st.upload_page;
	sc_st.area = AREA_BODY;
	sc_st.focus = 0;
	set_on_key(&sc_win, XKB_KEY_space, 0);
	set_on_key(&sc_win, XKB_KEY_Menu, 0);
	sc_check(!sc_st.editing && sc_st.popup == POPUP_NONE, "space and Menu on the drop zone should not start an edit or a menu");
	upq_set_options(&sc_st, true);
	sc_check(sc_st.pages[sc_st.upload_page].n == 1 + sc_st.upq->n_opts && upq_changes(sc_st.upq) == 1,
			 "Options should unfold the option rows and count one change");
	set_upload_drop(&sc_st, "/no/such/file.png");
	sc_check(sc_st.upq->n == 0 && strstr(sc_st.toast, "no such file"), "a missing file should be refused");
	char pic[600], two[1300];
	snprintf(pic, sizeof pic, "%s/up.txt", sc_root);
	sc_write_file(pic, "hello");
	snprintf(two, sizeof two, "file://%s\n%s\n", pic, sc_root);
	sc_check(set_upload_drop(&sc_st, two) == 1 && sc_st.upq->n == 1 && strcmp(sc_st.upq->files[0].path, pic) == 0,
			 "dropping a file and a folder should queue only the file");
	sc_check(set_upload_drop(&sc_st, pic) == 0 && sc_st.upq->n == 1, "the same file should not queue twice");
	set_apply(&sc_st, svc, "zipline");
	struct set_row *orig = set_find_row(&sc_st, "upload once services.zipline.headers.x-zipline-original-name");
	sc_check(orig && orig->info.kind == CFG_KIND_BOOL && strcmp(set_effective(&sc_st, orig), "false") == 0,
			 "keep the original name should be a toggle that starts off");
	if (orig) set_apply(&sc_st, orig, "true");
	struct set_row *exp = set_find_row(&sc_st, "upload once services.zipline.headers.x-zipline-deletes-at");
	sc_check(exp && exp->info.kind == CFG_KIND_ENUM && set_dd_count(exp) > 5, "expiry should be a dropdown of presets");
	if (exp) {
		set_apply(&sc_st, exp, "1d");
		sc_check(strcmp(set_dd_label(exp, set_dd_index_of(&sc_st, exp)), "1 day") == 0, "expiry should read 1 day, not 1d");
		set_apply(&sc_st, exp, NULL);
	}
	struct set_row *fname = set_find_row(&sc_st, "upload once services.zipline.headers.x-zipline-filename");
	if (fname) set_apply(&sc_st, fname, "renamed.txt");
	char *many = set_upload_overlay(sc_st.upq, 2);
	if (many && many[0]) {
		setenv("GRABIT_CONFIG", many, 1);
		struct config c = {0};
		config_load(&c);
		sc_check(!config_get(&c, "services.zipline.headers.x-zipline-filename"), "override file name should be skipped for several files");
		config_free(&c);
		unsetenv("GRABIT_CONFIG");
		unlink(many);
	}
	free(many);
	if (fname) set_apply(&sc_st, fname, NULL);
	set_apply(&sc_st, mv, "");
	char *ov = set_upload_overlay(sc_st.upq, 1);
	sc_check(ov && ov[0], "changed options should be written to an overlay");
	if (ov && ov[0]) {
		setenv("GRABIT_CONFIG", ov, 1);
		struct config c = {0};
		config_load(&c);
		const char *v = config_get(&c, "services.zipline.headers.x-zipline-max-views");
		const char *on = config_get(&c, "services.zipline.headers.x-zipline-original-name");
		sc_check((!v || !v[0]) && on && strcmp(on, "true") == 0 && strcmp(config_get(&c, "service"), "zipline") == 0,
				 "the overlay should clear max views and send the original name, got %s", v ? v : "nothing");
		config_free(&c);
		unsetenv("GRABIT_CONFIG");
		unlink(ov);
	}
	free(ov);
	char latin[700], uri[800];
	snprintf(latin, sizeof latin, "%s/caf\xe9.txt", sc_root);
	sc_write_file(latin, "x");
	snprintf(uri, sizeof uri, "file://%s/caf%%E9.txt\n", sc_root);
	sc_check(set_upload_drop(&sc_st, uri) == 1, "a file whose name is not utf-8 should still queue");
	sc_st.page = sc_st.upload_page;
	cairo_surface_t *up = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1000, 720);
	cairo_t *ucr = cairo_create(up);
	set_draw(&sc_win, ucr, 1000, 720);
	sc_check(cairo_status(ucr) == CAIRO_STATUS_SUCCESS, "a name that is not utf-8 should not break drawing: %s",
			 cairo_status_to_string(cairo_status(ucr)));
	cairo_destroy(ucr);
	cairo_surface_destroy(up);
	unlink(latin);
	ui_text_set(&sc_st.search, "max views");
	settings_filter(&sc_st);
	bool leaked = false;
	for (size_t i = 0; i < sc_st.results.n; i++)
		leaked |= sc_st.results.rows[i]->scratch;
	sc_check(!leaked, "search should not list the Upload page's one-off rows");
	ui_text_set(&sc_st.search, "");
	settings_filter(&sc_st);
	sc_st.page = sc_st.upload_page;
	sc_check(set_page_resettable(&sc_st, &sc_st.pages[sc_st.upload_page]) == 2, "two upload options should be resettable, got %zu",
			 set_page_resettable(&sc_st, &sc_st.pages[sc_st.upload_page]));
	set_reset_page_ask(&sc_st);
	set_toast_run(&sc_st);
	sc_check(!mv->once_value && (!orig || !orig->once_value), "resetting the Upload page should clear the one-off values");
	unlink(pic);
	settings_state_close(&sc_st);
}
