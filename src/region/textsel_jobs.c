// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "region/textsel_internal.h"

#include "region/input_internal.h"
#include "region/wlr_input_state.h"
#include "region/wlr_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#define TS_HINT_NO_TEXT "No text found; drag over text to recheck"

struct tr_arg {
	char *text;
	struct grabit_translate_opts opts;
	const char *target;
};

static int translate_child(int fd, void *arg) {
	struct tr_arg *t = arg;
	char *out = grabit_translate(t->text, t->target, &t->opts);
	if (!out) return 1;
	return grabit_write_all(fd, out, strlen(out)) == 0 ? 0 : 1;
}

static void finish_scan(struct ro_state *st, int status, struct grabit_buf *out) {
	struct ro_textsel *ts = &st->ts;
	int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
	if (code == TS_EXIT_NO_BIN) {
		textsel_set_note(ts, "Tesseract not installed");
		return;
	}
	if (code == TS_EXIT_NO_LANG) {
		textsel_set_note(ts, "No %s data for tesseract", grabit_ocr_lang(ts->cfg));
		return;
	}
	char *head = out->data;
	while (head && *head == TS_TICK)
		head++;
	char *nl = code == 0 && head ? strchr(head, '\n') : NULL;
	struct grabit_ocr_words found;
	if (!nl || grabit_ocr_parse_tsv(nl + 1, &found) != 0) {
		textsel_set_note(ts, "OCR failed; details in grabit.log");
		return;
	}
	if (!ts->bin) ts->bin = strndup(head, (size_t)(nl - head));
	enum ts_scan kind = ts->kind;
	ts->kind = TS_SCAN_FULL;
	int rc = kind != TS_SCAN_FULL ? textsel_splice_part(ts, &found) : 0;
	if (rc > 0) {
		grabit_ocr_words_free(&found);
		if (kind == TS_SCAN_GROW)
			textsel_note_status(ts);
		else
			textsel_set_note(ts, "Nothing new found there");
		return;
	}
	if (kind == TS_SCAN_FULL) {
		grabit_ocr_words_free(&ts->raw);
		ts->raw = found;
		ts->have_scan = true;
	}
	if (rc != 0 || textsel_relayout(st) != 0) {
		textsel_scan_oom(ts);
		return;
	}
	if (ts->words.n == 0) {
		textsel_set_note(ts, TS_HINT_NO_TEXT);
		return;
	}
	textsel_note_status(ts);
}

static void finish_translate(struct ro_state *st, int status, struct grabit_buf *out) {
	struct ro_textsel *ts = &st->ts;
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !out->data) {
		textsel_close_card(ts);
		textsel_set_note(ts, "Translate failed; details in grabit.log");
		return;
	}
	ts->translation = out->data;
	*out = (struct grabit_buf){0};
	grabit_utf8_repair(ts->translation);
	textsel_card_layout(st);
	textsel_note_status(ts);
}

size_t textsel_jobs(struct ro_state *st, struct grabit_job **out) {
	size_t n = 0;
	if (st->ts.scan.fd >= 0) out[n++] = &st->ts.scan;
	if (st->ts.tr.fd >= 0) out[n++] = &st->ts.tr;
	return n;
}

void textsel_job_ready(struct ro_state *st, struct grabit_job *j) {
	struct ro_textsel *ts = &st->ts;
	int status;
	pid_t pid = j->pid;
	if (!grabit_job_feed(j, &status)) {
		if (j == &ts->scan) region_render_request_redraw_all(st);
		return;
	}
	struct grabit_buf out = j->out;
	j->out = (struct grabit_buf){0};
	if (j == &ts->scan) {
		textsel_scan_cleanup(pid);
		if (!ts->on || !st->has_selection || rect_equal(ts->area, region_sel_rect(st))) {
			finish_scan(st, status, &out);
			if (ts->on) textsel_next_grow(st);
		}
	} else {
		finish_translate(st, status, &out);
	}
	grabit_buf_free(&out);
	if (ts->on) textsel_update_hover(st);
	ginp_refresh_cursor(st);
	region_render_request_redraw_all(st);
}

void textsel_translate(struct ro_state *st) {
	struct ro_textsel *ts = &st->ts;
	if (ts->tr.pid > 0 || !ts->words.n) return;
	struct tr_arg t = {.text = textsel_sel_text(ts, true)};
	if (!t.text) return;
	t.target = grabit_translate_setup(ts->cfg, NULL, &t.opts);
	if (!grabit_translate_available(&t.opts)) {
		free(t.text);
		textsel_set_note(ts, "translate-shell not installed");
		return;
	}
	snprintf(ts->tr_target, sizeof ts->tr_target, "%s", t.target);
	textsel_close_card(ts);
	int rc = grabit_job_start(&ts->tr, translate_child, &t, true);
	free(t.text);
	if (rc != 0) {
		textsel_set_note(ts, "Could not translate");
		return;
	}
	textsel_note_status(ts);
}
