// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "record/publish.h"

#include "clipboard/clipboard.h"
#include "history/history.h"
#include "notify/notify.h"
#include "record/ffmpeg.h"
#include "record/rec_cfg.h"
#include "sound/sound.h"
#include "upload/upload.h"
#include "util/log.h"
#include "util/util.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void maybe_compress(struct config *cfg, const struct publish_opts *po) {
	int max_mb = config_get_int_clamp(cfg, "recording.max_size_mb", 0, 0, 100000);
	if (max_mb <= 0) return;
	if (strcmp(po->format, "mp4") != 0) {
		log_debug("recording: max_size_mb only applies to mp4; skipping");
		return;
	}
	struct stat st;
	if (stat(po->output_path, &st) != 0 ||
		(long long)st.st_size <= (long long)max_mb * 1024 * 1024)
		return;
	log_info("recording: %lld bytes > %d MiB, compressing...",
			 (long long)st.st_size, max_mb);
	notify_send(&(struct notify_opts){
		.summary = "Compressing recording",
		.body = grabit_basename(po->output_path),
		.urgency = NOTIFY_LOW,
		.transient = true,
		.replaces = po->notify_id,
	});
	if (compress_to_target_size(po->ffmpeg_bin, po->output_path, max_mb,
								po->secs, po->stop) == 0) {
		if (stat(po->output_path, &st) == 0) {
			log_info("recording: compressed to %lld bytes",
					 (long long)st.st_size);
		}
	} else {
		log_warn("recording: compression failed; original kept");
	}
}

void record_publish(struct config *cfg, const struct publish_opts *po) {
	maybe_compress(cfg, po);
	grabit_sound_play(cfg);

	if (po->keep_locally) {
		puts(po->output_path);
		fflush(stdout);
	}
	if (!po->upload_service) {
		history_record_file(cfg, po->output_path, true);
		notify_send(&(struct notify_opts){
			.summary = "Recording saved",
			.body = po->output_path,
			.replaces = po->notify_id,
		});
		return;
	}

	notify_send(&(struct notify_opts){
		.summary = "Uploading recording",
		.body = po->upload_service,
		.urgency = NOTIFY_LOW,
		.transient = true,
		.replaces = po->notify_id,
	});
	struct upload_result ur = {0};
	int up_rc = upload_perform(po->upload_service, po->output_path, cfg,
							   po->chunked, &ur);
	if (up_rc == 0 && ur.url) {
		bool copied = clipboard_set_text(ur.url) == 0;
		history_record_upload(cfg, po->upload_service, po->keep_locally ? po->output_path : NULL, false,
							  true, &ur);
		puts(ur.url);
		fflush(stdout);
		notify_send(&(struct notify_opts){
			.summary = "Recording uploaded",
			.body = copied ? "link copied to clipboard"
						   : "link is on stdout; clipboard write failed",
			.replaces = po->notify_id,
		});
		if (!po->keep_locally) unlink(po->output_path);
	} else {
		char body[256];
		upload_friendly_error(&ur, body, sizeof body);
		log_error("recording upload failed; file kept at %s", po->output_path);
		log_error("  retry with: grabit -f %s --%s", po->output_path,
				  po->upload_service);
		char kept[512];
		snprintf(kept, sizeof kept, "%s\nkept at %s", body, po->output_path);
		notify_send(&(struct notify_opts){
			.summary = "Upload failed",
			.body = kept,
			.force = true,
			.replaces = po->notify_id,
		});
	}
	upload_result_free(&ur);
}
