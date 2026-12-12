// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _GNU_SOURCE
#include "settings_check.h"

#include "config/config.h"
#include "history/history.h"
#include "ui/settings/grid/grid.h"
#include "ui/settings/upload/queue.h"
#include "upload/upload.h"
#include "util/paths.h"
#include "util/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cairo/cairo.h>

static size_t page_rows_with(const char *title, const char *prefix) {
	for (size_t i = 0; i < sc_st.n_pages; i++) {
		if (strcmp(sc_st.pages[i].title, title) != 0) continue;
		size_t n = 0;
		for (size_t j = 0; j < sc_st.pages[i].n; j++)
			n += strncmp(sc_st.pages[i].rows[j]->key, prefix, strlen(prefix)) == 0;
		return n;
	}
	return 0;
}

void sc_check_history(void) {
	struct config c;
	sc_write_config("");
	config_load(&c);
	history_clear(HISTORY_ALL);
	char pic[600];
	snprintf(pic, sizeof pic, "%s/pic.png", sc_root);
	sc_write_file(pic, "x");
	history_record_file(&c, pic, false);
	struct upload_result zip = {.url = "https://z.example/u/a.png",
								.body = "{\"files\":[{\"id\":\"abc\"}]}"};
	config_set(&c, "services.zipline.domain", "https://z.example");
	history_record_upload(&c, "zipline", NULL, false, false, &zip);
	history_record_ocr(&c, "first line\nsecond", "eng", "de");

	struct stat sb;
	sc_check(stat(history_file(), &sb) == 0 && (sb.st_mode & 0777) == 0600,
			 "history.jsonl should be mode 0600");
	struct history_list l;
	history_load(HISTORY_MEDIA, &l);
	sc_check(l.n == 2 && l.v[0].kind == HISTORY_UPLOAD && l.v[1].kind == HISTORY_FILE,
			 "media history should list the upload first, then the file");
	if (l.n == 2) {
		sc_check(l.v[0].delete_url && strcmp(l.v[0].delete_url, "https://z.example/api/user/files/abc") == 0 &&
					 l.v[0].delete_auth,
				 "a zipline entry should carry its delete URL, got %s",
				 l.v[0].delete_url ? l.v[0].delete_url : "none");
		sc_check(history_find(&l, "2") == &l.v[1] && history_find(&l, l.v[0].id) == &l.v[0] &&
					 history_find(&l, "3") == NULL,
				 "entries should resolve by number and by id");
		sc_check(history_has_file(&l.v[1]) && !history_host_keeps(&l.v[0]),
				 "the file entry should see its file, the zipline one a delete");
		char sum[600];
		history_delete_summary(&l.v[1], HISTORY_DELETE_BOTH, sum, sizeof sum);
		sc_check(strstr(sum, "pic.png") && strstr(sum, "forget it"), "delete summary was %s", sum);
	}
	history_list_free(&l);

	struct upload_result sx = {.url = "https://s.example/x", .del_url = "https://s.example/del/x"};
	history_record_upload(&c, "my-sxcu", NULL, false, false, &sx);
	struct upload_result nest = {.url = "https://n.example/x"};
	history_record_upload(&c, "nest", NULL, false, false, &nest);
	history_load(HISTORY_UPLOAD, &l);
	sc_check(l.n == 3 && l.v[1].delete_url && !l.v[1].delete_auth && history_host_keeps(&l.v[0]),
			 "sxcu entries should keep the DeletionURL; nest should have no delete");
	history_list_free(&l);

	config_set(&c, "history.ocr", "false");
	history_record_ocr(&c, "skipped", "eng", NULL);
	config_set(&c, "history.enabled", "false");
	history_record_file(&c, pic, false);
	history_load(HISTORY_ALL, &l);
	sc_check(l.n == 5, "toggles off should record nothing, got %zu entries", l.n);
	char id[64] = "";
	if (l.n) snprintf(id, sizeof id, "%s", l.v[l.n - 1].id);
	history_list_free(&l);
	config_free(&c);

	char *taken = NULL;
	sc_check(history_take(id, 0, &taken) == 1 && taken, "take should hand back the removed line");
	sc_check(history_restore(taken) == 0, "restore should succeed");
	history_load(HISTORY_ALL, &l);
	sc_check(l.n == 5 && strcmp(l.v[l.n - 1].id, id) == 0, "a restored entry should go back to its place by time");
	history_list_free(&l);
	free(taken);
	sc_check(history_remove(id) == 0 && history_remove(id) == 1, "remove should drop an entry once");
	sc_open_settings("");
	struct set_page *gen = &sc_st.pages[0];
	bool in_hist = false, broken = false;
	for (size_t i = 0; i < gen->n; i++) {
		bool h = gen->rows[i]->section && strcmp(gen->rows[i]->section, "History") == 0;
		if (in_hist && !h) broken = true;
		in_hist |= h;
	}
	sc_check(in_hist && !broken, "General should end with one unbroken History group");
	settings_state_close(&sc_st);
	struct config oc = {0};
	history_record_ocr(&oc, "alpha line\nsecret second line words", "eng", NULL);
	sc_open_settings("");
	ui_text_set(&sc_st.search, "secret");
	settings_filter(&sc_st);
	sc_check(sc_st.results.n == 1, "search should find OCR text past the first line, got %zu", sc_st.results.n);
	ui_text_set(&sc_st.search, "copy");
	settings_filter(&sc_st);
	bool ocr_hit = false;
	for (size_t i = 0; i < sc_st.results.n; i++)
		ocr_hit |= strncmp(sc_st.results.rows[i]->key, "grabit history copy --ocr", 25) == 0;
	sc_check(!ocr_hit, "OCR rows should not match on their key");
	settings_state_close(&sc_st);
	struct history_list ol;
	history_load(HISTORY_OCR, &ol);
	if (ol.n) history_remove(ol.v[0].id);
	history_list_free(&ol);
	sc_check(history_clear(HISTORY_OCR) == 1, "clearing OCR should forget one entry");
	history_load(HISTORY_ALL, &l);
	sc_check(l.n == 3, "three uploads should remain, got %zu", l.n);
	history_list_free(&l);

	sc_open_settings("");
	sc_check(sc_st.hist.n == 3 && set_hist_grid_h(&sc_st) > 100, "the History grid should hold 3 entries, got %zu and h %.0f", sc_st.hist.n, set_hist_grid_h(&sc_st));
	sc_check(page_rows_with("OCR history", "grabit history copy --ocr ") == 0, "the OCR page should be empty");
	struct set_row *clear = set_find_row(&sc_st, "grabit history clear");
	sc_check(clear && clear->button && strstr(clear->hint, "3"), "the clear row should count 3 entries");
	sc_check(sc_st.history_page + 2 == sc_st.n_pages && sc_st.pages[sc_st.history_page].bottom &&
				 sc_st.pages[sc_st.ocr_history_page].bottom && !sc_st.pages[0].bottom,
			 "History and OCR history should be the last two pages, pinned to the bottom");
	sc_st.view_h = 720;
	struct set_hist_grid *g = sc_st.grid;
	sc_check(g && set_hist_grid_h(&sc_st) > 0 && g->n_items == 3 && g->n_heads == 1 &&
				 strcmp(g->heads[0].label, "Today") == 0,
			 "the grid should hold 3 entries under one Today header");
	g->type = GT_SAVED;
	g->dirty = true;
	set_hist_grid_h(&sc_st);
	sc_check(g->n_items == 0, "the Saved filter should hide uploads, got %zu", g->n_items);
	g->type = GT_ALL;
	snprintf(g->service, sizeof g->service, "nest");
	g->dirty = true;
	set_hist_grid_h(&sc_st);
	sc_check(g->n_items == 1, "the service filter should keep only nest, got %zu", g->n_items);
	g->service[0] = '\0';
	ui_text_set(&g->query, "Z.EXAMPLE");
	g->dirty = true;
	set_hist_grid_h(&sc_st);
	sc_check(g->n_items == 1, "search should match the link case-insensitively, got %zu", g->n_items);
	ui_text_set(&g->query, "");
	g->size = GS_SMALL;
	g->dirty = true;
	set_hist_grid_h(&sc_st);
	sc_check(g->n_items == 0, "uploads with no file have no size, got %zu", g->n_items);
	g->size = GS_ANY;
	g->dirty = true;
	sc_check(sc_st.upload_page + 1 == sc_st.history_page && sc_st.pages[sc_st.upload_page].bottom &&
				 set_side_row_y(&sc_st, sc_st.upload_page) > set_side_row_y(&sc_st, sc_st.upload_page - 1) + 64,
			 "the bottom pages should sit apart from the rest");
	settings_state_close(&sc_st);

	history_clear(HISTORY_ALL);
	char img[600];
	snprintf(img, sizeof img, "%s/thumb.png", sc_root);
	cairo_surface_t *px = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 48);
	cairo_surface_write_to_png(px, img);
	cairo_surface_destroy(px);
	struct config rc = {0};
	for (int i = 0; i < 6; i++)
		history_record_file(&rc, img, false);
	sc_open_settings("");
	sc_st.page = sc_st.history_page;
	sc_st.view_h = 720;
	set_hist_grid_h(&sc_st);
	int64_t t0 = grabit_now_ms();
	for (int i = 0; i < 4; i++)
		set_refresh_history(&sc_st);
	int64_t took = grabit_now_ms() - t0;
	sc_check(took < 500, "refreshing the history with loaders running took %lld ms", (long long)took);
	struct set_hist_action acts[SET_MAX_ACTIONS];
	size_t na = sc_st.hist.n ? set_hist_actions(&sc_st.hist.v[0], acts) : 0, up = SET_NONE;
	for (size_t i = 0; i < na; i++)
		if (strncmp(acts[i].label, "Upload to", 9) == 0) up = i;
	sc_check(up != SET_NONE, "a saved file should offer Upload to");
	if (up != SET_NONE) {
		acts[up].fn(&sc_st, sc_st.hist.v[0].id);
		sc_check(sc_st.popup == POPUP_NONE && sc_st.toast[0], "Upload to with no service set up should explain why");
	}
	settings_state_close(&sc_st);
	char sxcu[600];
	snprintf(sxcu, sizeof sxcu, "%s/uploaders", paths_config_dir());
	paths_mkdir_p(sxcu, 0755);
	snprintf(sxcu, sizeof sxcu, "%s/uploaders/mock.sxcu", paths_config_dir());
	sc_write_file(sxcu, "{\"Version\":\"14.0.0\",\"Name\":\"mock\",\"RequestMethod\":\"POST\","
						"\"RequestURL\":\"http://127.0.0.1:9/up\",\"Body\":\"MultipartFormData\","
						"\"FileFormName\":\"file\",\"URL\":\"{json:url}\"}");
	sc_open_settings("");
	sc_st.page = sc_st.history_page;
	sc_st.view_h = 720;
	set_hist_grid_h(&sc_st);
	viewer_show(&sc_st, 0);
	cairo_surface_t *frame = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1000, 720);
	cairo_t *fcr = cairo_create(frame);
	set_draw(&sc_win, fcr, 1000, 720);
	g = sc_st.grid;
	for (size_t i = 0; g && i < g->n_acts; i++)
		if (strncmp(g->acts[i].label, "Upload to", 9) == 0) {
			g->view_ran = i;
			g->acts[i].fn(&sc_st, g->view_id);
		}
	sc_check(sc_st.popup == POPUP_ACTIONS && sc_st.popup_act_n == 1 && strcmp(sc_st.popup_acts[0].label, "mock") == 0,
			 "Upload to in the viewer should list the one ready uploader");
	cairo_destroy(fcr);
	cairo_surface_destroy(frame);
	settings_state_close(&sc_st);
	unlink(sxcu);
	unlink(img);
	history_clear(HISTORY_ALL);
	for (int i = 0; i < 20; i++) {
		if (fork() != 0) continue;
		struct config k = {0};
		for (int j = 0; j < 10; j++)
			history_record_ocr(&k, "concurrent text that is long enough to need a few writes", "eng", NULL);
		_exit(0);
	}
	while (wait(NULL) > 0)
		;
	history_load(HISTORY_ALL, &l);
	sc_check(l.n == 200, "20 parallel writers should leave 200 entries, got %zu", l.n);
	history_list_free(&l);
	history_clear(HISTORY_ALL);
	unlink(pic);
}
