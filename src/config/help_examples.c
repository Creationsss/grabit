// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700

#include "app/args.h"
#include "config/internal.h"
#include "region/edit_persist.h"
#include "region/keys/keybinds.h"
#include "region/region.h"
#include "util/util.h"

#include <string.h>

struct example {
	const char *key;
	const char *example;
	const char *def;
};

static const struct example EXAMPLES[] = {
	{"notifications", "true|false", "true"},
	{"log.enabled", "true|false", "true"},
	{"also_save", "true|false", "false"},
	{"save_captures", "true|false (use also_save)", "false"},
	{"save_state", "true|false", "true"},
	{"save_dir", "~/Pictures", NULL},
	{"filename", "%Y-%m-%d-%H-%M-%S", NULL},
	{"filename_preset", "date|random|uuid|timestamp", "date"},
	{"service", "zipline|nest|fakecrime|ez|guns|pixelvault", NULL},
	{"format", "png|jpeg|webp", "png"},
	{"region.magnifier_edits", "true|false", "true"},
	{"edit.eyedropper_edits", "true|false", "true"},
	{"recording.fps", "1-120", "30"},
	{"recording.crf", "0-51", "23"},
	{"recording.format", "mp4|webm|gif", "mp4"},
	{"recording.max_size_mb", "100 (0 to disable)", "0"},
	{"recording.cursor", "true|false", "true"},
	{"recording.show_dimensions", "true|false", "true"},
	{"recording.tray", "true|false", "true"},
	{"recording.ffmpeg", "ffmpeg | /usr/bin/ffmpeg", "ffmpeg"},
	{"recording.preset", "ultrafast|superfast|veryfast|faster|fast|medium|slow|slower|veryslow", "fast"},
	{"recording.tune", "film|animation|grain|stillimage|psnr|ssim|fastdecode|zerolatency (empty to disable)", NULL},
	{"recording.pix_fmt", "yuv420p|yuv422p|yuv444p|yuv420p10le", "yuv420p"},
	{"edit.color", "#RRGGBB or red|yellow|green|blue|black|white", "#FF3030"},
	{"edit.width", "1..20", "4"},
	{"edit.always", "true|false", "false"},
	{"edit.instant_capture", "true|false", "false"},
	{"edit.start_with_tool", "true|false", "false"},
	{"edit.mode", "overlay|window", "overlay"},
	{"edit.toolbar_placement", "top|attach", "top"},
	{"edit.toolbar_output", "<output name, e.g. DP-1; empty = primary>", NULL},
	{"edit.toolbar_pos", "<output>:<x>,<y> (written automatically when the toolbar is dragged)", NULL},
	{"sound.enabled", "true|false", "false"},
	{"sound.player", "pw-play | paplay | play | aplay | <abs path>", NULL},
	{"sound.file", "<path to .oga/.wav file>", NULL},
	{"png.level", "0-9", "1"},
	{"jpeg.quality", "1..100", "90"},
	{"webp.quality", "0..100", "85"},
	{"webp.lossless", "true|false", "false"},
	{"capture.backend", "auto|wlr|ext|kwin", "auto"},
	{"capture.hdr", "true|false", "false"},
	{"capture.cursor", "true|false", "true"},
	{"history.enabled", "true|false", "true"},
	{"history.ocr", "true|false", "true"},
	{"history.confirm_delete", "true|false", "true"},
	{"plugins.confirm_remove", "true|false", "true"},
	{"gui.radius", "auto|0..100", "0"},
	{"region.snap_animation", "true|false", "false"},
	{"region.snap_ignore", "orbolay,neru-overlay", ""},
	{"region.window_radius", "auto|0..100", "auto"},
	{"region.window_borders", "true|false", "false"},
	{"region.window_snap", "true|false", "true"},
	{"region.confirm", "true|false", "false"},
	{"region.show_coords", "true|false", "false"},
	{"capture.delay_secs", "0..3600 (seconds to wait before capturing)", "0"},
	{"region.repeat_last", "true|false", "false"},
	{"gui.settings_page", "<page title> (written automatically when the settings window closes)", NULL},
	{"gui.settings_size", "<width>x<height> (written automatically when the settings window closes)", NULL},
	{"region.last", "<x>,<y>,<w>,<h> (written automatically after each region capture)", NULL},
	{"edit.smooth", "true|false", "false"},
	{"edit.multi_select", "ctrl|shift|alt|super", "ctrl"},
	{"services.zipline.chunked", "true|false", "false"},
	{"services.zipline.chunk_size", "1-95 (MiB per chunk)", "25"},
	{"translate.target", "<iso-639-1 code, e.g. en|ja|de|es>", "en"},
	{"translate.backend", "trans|libretranslate|deepl", "trans"},
	{"translate.url", "http://localhost:5000", NULL},
	{"translate.api_key", "<libretranslate api key, if the server needs one>", NULL},
	{"text_card.dismiss_secs", "0-600 (0 = stay until replaced)", "8"},
	{"text_card.position", "top-left|top-center|top-right|bottom-left|bottom-center|bottom-right|center", "top-right"},
	{"text_card.output", "<output name, e.g. DP-1, HDMI-A-1; empty = primary>", NULL},
	{"preview.enabled", "true|false", "false"},
	{"preview.size", "100-800", "300"},
	{"preview.position", "top-left|top-center|top-right|bottom-left|bottom-center|bottom-right|center", "bottom-right"},
	{"preview.output", "<output name, e.g. DP-1; empty = primary>", NULL},
	{"preview.dismiss_secs", "0-600 (0 = stay until next capture)", "5"},
	{"tray.icon", "<icon name from your icon theme, or /path/to/icon.png|.svg>", "hand"},
	{"ocr.tesseract", "tesseract | /usr/local/bin/tesseract", "tesseract"},
	{"ocr.lang", "eng | deu | jpn | eng+deu", "eng"},
};

int cfg_help_example_for_key(const char *key, const char **example_out, const char **def_out) {
	*def_out = NULL;
	if (strcmp(key, "default_action") == 0) {
		*example_out = grabit_join_names(grabit_action_names);
		*def_out = "copy";
		return 0;
	}
	if (strcmp(key, "edit.tool") == 0) {
		*example_out = grabit_join_names(grabit_tool_names);
		*def_out = "pen";
		return 0;
	}
	if (strcmp(key, "edit.line_style") == 0) {
		*example_out = grabit_join_names(grabit_line_style_names);
		*def_out = "solid";
		return 0;
	}
	if (strcmp(key, "edit.swatches") == 0) {
		*example_out = "<six colors>; `set edit.swatches <n> <color>` sets one, and <color> may be `default`";
		*def_out = edit_swatches_default_text();
		return 0;
	}
	for (size_t i = 0; i < sizeof EXAMPLES / sizeof EXAMPLES[0]; i++) {
		if (strcmp(EXAMPLES[i].key, key) != 0) continue;
		*example_out = EXAMPLES[i].example;
		*def_out = EXAMPLES[i].def;
		return 0;
	}
	const char *kb_def = region_keybind_default(key);
	if (kb_def) {
		*example_out = kb_def;
		*def_out = kb_def;
		return 0;
	}
	return gcfg_help_example_grouped(key, example_out);
}
