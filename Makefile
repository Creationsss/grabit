.DEFAULT_GOAL := all

VERSION    := 0.9.0
NAME       := grabit

BUILDDIR   := build
PREFIX     ?= /usr/local
MANDIR     ?= $(PREFIX)/share/man
DESTDIR    ?=
CC              ?= cc
PKG_CONFIG      ?= pkg-config
WAYLAND_SCANNER ?= wayland-scanner

WARN := \
	-Wall -Wextra -Wpedantic -Wshadow \
	-Wstrict-prototypes -Wmissing-prototypes \
	-Wvla -Wformat=2 -Wformat-security \
	-Wnull-dereference -Wpointer-arith

HARDEN := \
	-fstack-protector-strong -fno-plt -fno-common -D_FORTIFY_SOURCE=2

CFLAGS  ?= -O2 -g
CFLAGS  += -std=c17 $(WARN) $(HARDEN) \
           -Isrc -I$(BUILDDIR) \
           -MMD -MP
LDFLAGS ?=
LDLIBS  ?=

PKGS_CORE := json-c libcurl wayland-client wayland-cursor cairo fontconfig libpng xkbcommon dbus-1

CFLAGS    += $(shell $(PKG_CONFIG) --cflags $(PKGS_CORE)) -pthread
LDLIBS    += $(shell $(PKG_CONFIG) --libs   $(PKGS_CORE)) -lmagic -lrt -lm -pthread

HAVE_PIPEWIRE := $(shell $(PKG_CONFIG) --exists libpipewire-0.3 && echo 1)
ifeq ($(HAVE_PIPEWIRE),1)
  CFLAGS += -DHAVE_PIPEWIRE $(shell $(PKG_CONFIG) --cflags libpipewire-0.3 | sed 's/-I/-isystem /g')
  LDLIBS += $(shell $(PKG_CONFIG) --libs libpipewire-0.3)
endif

HAVE_PNG_HDR := $(shell $(CC) tools/png_hdr_probe.c \
	$(shell $(PKG_CONFIG) --cflags libpng) $(shell $(PKG_CONFIG) --libs libpng) \
	-o /dev/null >/dev/null 2>&1 && echo 1)
ifeq ($(HAVE_PNG_HDR),1)
  CFLAGS += -DHAVE_PNG_HDR
endif

HAVE_FRIBIDI := $(shell $(PKG_CONFIG) --exists fribidi && echo 1)
ifeq ($(HAVE_FRIBIDI),1)
  CFLAGS += -DHAVE_FRIBIDI $(shell $(PKG_CONFIG) --cflags fribidi)
  LDLIBS += $(shell $(PKG_CONFIG) --libs fribidi)
endif

HAVE_JPEG := $(shell $(PKG_CONFIG) --exists libjpeg && echo 1)
HAVE_WEBP := $(shell $(PKG_CONFIG) --exists libwebp && echo 1)

ifeq ($(HAVE_JPEG),1)
  CFLAGS += -DHAVE_JPEG $(shell $(PKG_CONFIG) --cflags libjpeg)
  LDLIBS += $(shell $(PKG_CONFIG) --libs libjpeg)
endif
ifeq ($(HAVE_WEBP),1)
  CFLAGS += -DHAVE_WEBP $(shell $(PKG_CONFIG) --cflags libwebp)
  LDLIBS += $(shell $(PKG_CONFIG) --libs libwebp)
endif

WL_PROTOCOLS := \
	viewporter \
	fractional-scale-v1 \
	cursor-shape-v1 \
	tablet-unstable-v2 \
	wlr-screencopy-unstable-v1 \
	wlr-data-control-unstable-v1 \
	ext-data-control-v1 \
	wlr-layer-shell-unstable-v1 \
	xdg-output-unstable-v1 \
	xdg-shell \
	ext-image-capture-source-v1 \
	ext-foreign-toplevel-list-v1 \
	ext-image-copy-capture-v1 \
	wlr-foreign-toplevel-management-unstable-v1 \
	zkde-screencast-unstable-v1 \
	color-management-v1

WL_PROTO_DIR     := $(BUILDDIR)/protocols
WL_PROTO_HEADERS := $(addprefix $(WL_PROTO_DIR)/,$(addsuffix -client-protocol.h,$(WL_PROTOCOLS)))
WL_PROTO_SRCS    := $(addprefix $(WL_PROTO_DIR)/,$(addsuffix -protocol.c,$(WL_PROTOCOLS)))
WL_PROTO_OBJS    := $(WL_PROTO_SRCS:%.c=%.o)

CFLAGS += -I$(WL_PROTO_DIR)
CFLAGS := $(CFLAGS)

$(WL_PROTO_DIR)/%-client-protocol.h: protocols/%.xml | $(WL_PROTO_DIR)
	$(WAYLAND_SCANNER) client-header $< $@

$(WL_PROTO_DIR)/%-protocol.c: protocols/%.xml | $(WL_PROTO_DIR)
	$(WAYLAND_SCANNER) private-code $< $@

$(WL_PROTO_DIR):
	@mkdir -p $@

GIT_COMMIT ?= $(shell git describe --always --dirty=+ --abbrev=8 --exclude='*' 2>/dev/null)

.PHONY: force-version
force-version:

$(BUILDDIR)/version.h: force-version
	@mkdir -p $(@D); printf '#define GRABIT_VERSION "%s"\n#define GRABIT_COMMIT "%s"\n' \
		'$(VERSION)' '$(GIT_COMMIT)' > $@.tmp
	@cmp -s $@.tmp $@ || mv -f $@.tmp $@; rm -f $@.tmp


GRABIT_SRCS := \
	src/main.c \
	src/app/help.c \
	src/app/source.c \
	src/app/capture.c \
	src/app/save_opts.c \
	src/app/actions.c \
	src/app/ocr.c \
	src/app/dispatch.c \
	src/capture/edit_file.c \
	src/app/args.c \
	src/app/args_names.c \
	src/util/log.c \
	src/util/paths.c \
	src/util/util.c \
	src/util/str.c \
	src/util/buf.c \
	src/util/shm.c \
	src/util/proc.c \
	src/util/lock.c \
	src/util/dbus.c \
	src/wl/cursor.c \
	src/config/config.c \
	src/config/parse.c \
	src/config/state.c \
	src/config/kv.c \
	src/config/save.c \
	src/config/patch.c \
	src/config/patch_lines.c \
	src/config/schema.c \
	src/config/keys.c \
	src/config/zipline.c \
	src/config/cli.c \
	src/config/cli_get.c \
	src/config/cli_help.c \
	src/config/help_examples.c \
	src/config/help_groups.c \
	src/app/subcmd.c \
	src/util/template.c \
	src/ui/cairo_util.c \
	src/ui/theme.c \
	src/ui/window.c \
	src/ui/frame.c \
	src/ui/scroll.c \
	src/ui/input.c \
	src/ui/pointer.c \
	src/ui/dnd.c \
	src/ui/glyphs.c \
	src/ui/text.c \
	src/ui/widgets.c \
	src/ui/icons/icons.c \
	src/ui/icons/themes.c \
	src/ui/icons/render.c \
	src/ui/settings/settings.c \
	src/ui/settings/apply.c \
	src/ui/settings/main.c \
	src/ui/settings/keys.c \
	src/ui/settings/values.c \
	src/ui/settings/lists.c \
	src/ui/settings/pages.c \
	src/ui/settings/page_rows.c \
	src/ui/settings/icon_scan.c \
	src/ui/settings/render.c \
	src/ui/settings/layout.c \
	src/ui/settings/controls.c \
	src/ui/settings/chrome.c \
	src/ui/settings/popup.c \
	src/ui/settings/input.c \
	src/ui/settings/motion.c \
	src/ui/settings/actions.c \
	src/ui/settings/keyboard.c \
	src/ui/settings/drop.c \
	src/ui/settings/plugins.c \
	src/ui/settings/history.c \
	src/ui/settings/hist_jobs.c \
	src/ui/settings/hist_actions.c \
	src/ui/settings/upload/queue.c \
	src/ui/settings/upload/run.c \
	src/ui/settings/upload/opts.c \
	src/ui/settings/upload/draw.c \
	src/ui/settings/upload/panels.c \
	src/ui/settings/upload/icons.c \
	src/ui/settings/upload/input.c \
	src/ui/settings/grid/grid.c \
	src/ui/settings/grid/layout.c \
	src/ui/settings/grid/draw.c \
	src/ui/settings/grid/input.c \
	src/ui/settings/grid/keys.c \
	src/ui/settings/grid/thumbs.c \
	src/ui/settings/grid/io.c \
	src/ui/settings/grid/media.c \
	src/ui/settings/grid/media_ff.c \
	src/ui/settings/grid/player.c \
	src/ui/settings/grid/viewer.c \
	src/ui/settings/grid/viewer_draw.c \
	src/ui/settings/grid/viewer_input.c \
	src/ui/settings/dialog.c \
	src/ui/settings/tests.c \
	src/ui/settings/capture.c \
	src/wm/wm.c \
	src/wm/ipc.c \
	src/wm/hyprland.c \
	src/wm/hyprland_windows.c \
	src/wm/hyprland_layers.c \
	src/wm/niri.c \
	src/wm/niri_windows.c \
	src/wm/sway.c \
	src/wm/umbriel.c \
	src/wm/aqueous.c \
	src/util/mime.c \
	src/wl/wl.c \
	src/wl/xkb.c \
	src/wl/toplevel.c \
	src/wl/color.c \
	src/wl/output.c \
	src/wl/monitors.c \
	src/wl/registry.c \
	src/capture/capture.c \
	src/capture/pixels.c \
	src/capture/pixels_shm.c \
	src/capture/backend/wlr_screencopy.c \
	src/capture/backend/ext_image_copy.c \
	src/capture/backend/ext_session.c \
	src/capture/backend/kwin_screenshot.c \
	src/capture/backend/kwin_reply.c \
	src/capture/save.c \
	src/capture/encode/png.c \
	src/capture/encode/png_hdr.c \
	src/capture/tonemap.c \
	src/capture/encode/jpeg.c \
	src/capture/encode/webp.c \
	src/capture/transform.c \
	src/capture/freeze.c \
	src/capture/region_plan.c \
	src/region/annotate/annotate.c \
	src/region/annotate/paint.c \
	src/region/annotate/stroke.c \
	src/region/annotate/blur.c \
	src/region/toolbar/toolbar.c \
	src/region/toolbar/tooltip.c \
	src/region/toolbar/layout.c \
	src/region/toolbar/icons.c \
	src/region/toolbar/icons_actions.c \
	src/region/toolbar/color_picker.c \
	src/region/toolbar/color_picker_render.c \
	src/region/toolbar/tool_picker.c \
	src/region/textsel/textsel.c \
	src/region/textsel/jobs.c \
	src/region/textsel/scan.c \
	src/region/textsel/crop.c \
	src/region/textsel/merge.c \
	src/region/textsel/sel.c \
	src/region/textsel/input.c \
	src/region/textsel/key.c \
	src/region/textsel/layout.c \
	src/region/textsel/wrap.c \
	src/region/textsel/draw.c \
	src/region/textsel/segs.c \
	src/region/textsel/seg_join.c \
	src/region/textsel/ink.c \
	src/region/textsel/strip.c \
	src/region/render/magnifier.c \
	src/region/keys/keybinds.c \
	src/region/keys/match.c \
	src/region/keys/parse.c \
	src/region/keys/capture.c \
	src/region/keys/capture_input.c \
	src/region/keys/capture_render.c \
	src/region/edit_persist.c \
	src/util/json_path.c \
	src/clipboard/clipboard.c \
	src/clipboard/send.c \
	src/clipboard/wlr_data_control.c \
	src/clipboard/ext_data_control.c \
	src/notify/dbus.c \
	src/region/wlr_layer.c \
	src/region/select_state.c \
	src/region/snap.c \
	src/region/render/render.c \
	src/region/input/input.c \
	src/region/input/keyboard.c \
	src/region/input/text.c \
	src/region/input/pointer.c \
	src/region/input/button.c \
	src/region/input/press.c \
	src/region/input/gesture.c \
	src/region/input/anno_sel.c \
	src/region/input/nudge.c \
	src/region/input/undo.c \
	src/region/render/frame.c \
	src/region/render/paint.c \
	src/region/render/buffer.c \
	src/region/input/state.c \
	src/region/window.c \
	src/region/window_view.c \
	src/record/record.c \
	src/record/setup.c \
	src/record/loop.c \
	src/record/segments.c \
	src/record/publish.c \
	src/record/ring.c \
	src/record/ffmpeg.c \
	src/record/pid.c \
	src/record/compose.c \
	src/record/overlay.c \
	src/record/controls/controls.c \
	src/record/screencast/screencast.c \
	src/record/screencast/pw.c \
	src/record/screencast/pw_stub.c \
	src/record/screencast/sc_kde.c \
	src/record/screencast/sc_gnome.c \
	src/record/controls/controls_input.c \
	src/record/controls/controls_render.c \
	src/tray/apptray.c \
	src/tray/menu.c \
	src/tray/menu_layout.c \
	src/tray/sni.c \
	src/tray/sni_props.c \
	src/tray/tray.c \
	src/upload/upload.c \
	src/upload/curl.c \
	src/upload/services.c \
	src/upload/errors.c \
	src/upload/zipline.c \
	src/upload/sxcu_parse.c \
	src/upload/sxcu_template.c \
	src/upload/sxcu_tmpl_util.c \
	src/upload/sxcu_request.c \
	src/upload/sxcu_upload.c \
	src/upload/sxcu_dir.c \
	src/upload/sxcu_cli.c \
	src/upload/test.c \
	src/history/history.c \
	src/history/record.c \
	src/history/rewrite.c \
	src/history/cli.c \
	src/plugin/manifest.c \
	src/plugin/paths.c \
	src/plugin/spawn.c \
	src/plugin/lock.c \
	src/plugin/fetch.c \
	src/plugin/state.c \
	src/plugin/install.c \
	src/plugin/update.c \
	src/plugin/cli.c \
	src/plugin/dispatch.c \
	src/ocr/tesseract.c \
	src/ocr/translate.c \
	src/ocr/translate_libre.c \
	src/ocr/translate_deepl.c \
	src/ocr/words.c \
	src/ocr/merge.c \
	src/ocr/flatten.c \
	src/ocr/prune.c \
	src/sound/sound.c \
	src/pin/pin.c \
	src/pin/pin_cursor.c \
	src/pin/pin_outputs.c \
	src/pin/spawn.c \
	src/pin/pin_render.c \
	src/pin/pin_input.c \
	src/pin/pin_ipc.c \
	src/pin/text_card.c \
	src/capture/preview.c

GRABIT_VENDOR_SRCS := \
	src/vendor/tomlc99/toml.c \
	src/vendor/sha256/sha256.c \
	src/vendor/nanosvg/nanosvg.c

GRABIT_OBJS := $(GRABIT_SRCS:%.c=$(BUILDDIR)/%.o) \
               $(GRABIT_VENDOR_SRCS:%.c=$(BUILDDIR)/%.o) \
               $(WL_PROTO_OBJS)
GRABIT_BIN  := $(BUILDDIR)/grabit

CHECK_SRCS  := tools/check_headers.c
DOCS_SRCS   := tools/check_docs.c
CHECK_OBJS  := $(CHECK_SRCS:%.c=$(BUILDDIR)/%.o)
CHECK_BIN   := $(BUILDDIR)/check_headers
DOCS_OBJS   := $(DOCS_SRCS:%.c=$(BUILDDIR)/%.o)
DOCS_BIN    := $(BUILDDIR)/check_docs
SETCHK_SRCS := tools/settings_check.c tools/settings_check_upload.c tools/settings_check_history.c tools/settings_check_media.c
SETCHK_OBJS := $(SETCHK_SRCS:%.c=$(BUILDDIR)/%.o)
SETCHK_BIN  := $(BUILDDIR)/settings_check

OBJS := $(GRABIT_OBJS) $(CHECK_OBJS) $(DOCS_OBJS) $(SETCHK_OBJS)
DEPS := $(OBJS:.o=.d)

.PHONY: all
all: $(GRABIT_BIN)

$(GRABIT_BIN): $(GRABIT_OBJS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

.PHONY: release-bin
release-bin:
	@test -n "$(OUT)" || { echo "release-bin: set OUT=<file>" >&2; exit 1; }
	$(MAKE) clean
	$(MAKE) all LDFLAGS="-Wl,--strip-all"
	$(GRABIT_BIN) --version
	mv $(GRABIT_BIN) $(OUT)
	sha256sum $(OUT) | tee $(OUT).sha256

$(CHECK_BIN): $(CHECK_OBJS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

$(DOCS_BIN): $(DOCS_OBJS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

$(SETCHK_BIN): $(SETCHK_OBJS) $(filter-out $(BUILDDIR)/src/main.o,$(GRABIT_OBJS))
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILDDIR)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<

$(GRABIT_OBJS) $(SETCHK_OBJS): | $(WL_PROTO_HEADERS) $(BUILDDIR)/version.h

$(WL_PROTO_DIR)/%.o: $(WL_PROTO_DIR)/%.c
	$(CC) $(filter-out -Wpedantic -Wmissing-prototypes -Wstrict-prototypes,$(CFLAGS)) -c -o $@ $<

VENDOR_WARN_OFF := -Wpedantic -Wmissing-prototypes -Wstrict-prototypes -Wshadow -Wnull-dereference

$(BUILDDIR)/src/vendor/%.o: src/vendor/%.c
	@mkdir -p $(@D)
	$(CC) $(filter-out $(VENDOR_WARN_OFF),$(CFLAGS)) -Wno-sign-compare -c -o $@ $<

.PHONY: check-docs
check-docs: $(GRABIT_BIN) $(DOCS_BIN)
	@d=$$(mktemp -d) && XDG_CONFIG_HOME=$$d/config XDG_STATE_HOME=$$d/state XDG_CACHE_HOME=$$d/cache \
		$(DOCS_BIN) $(GRABIT_BIN) $(NAME) $(VERSION) $(PKGS_CORE); rc=$$?; rm -rf "$$d"; exit $$rc

.PHONY: check-settings
check-settings: $(SETCHK_BIN)
	@$(SETCHK_BIN)

.PHONY: test
.PHONY: check-headers-standalone
check-headers-standalone: | $(WL_PROTO_HEADERS) $(BUILDDIR)/version.h
	@fail=0; \
	for h in $$(find src tools -name '*.h' ! -path 'src/vendor/*'); do \
		out=$$(echo "#include \"$$h\"" | $(CC) $(filter-out -MMD -MP,$(CFLAGS)) -fsyntax-only -xc - 2>&1) \
			|| { echo "not self-contained: $$h"; echo "$$out" | head -3; fail=1; }; \
	done; \
	[ $$fail -eq 0 ] || { echo "a header does not compile on its own"; exit 1; }; \
	echo "headers self-contained"

test: $(CHECK_BIN) check-docs check-headers-standalone check-settings
	$(CHECK_BIN) --check src

.PHONY: apply-headers
apply-headers: $(CHECK_BIN)
	$(CHECK_BIN) --apply src

FMT_SRCS := $(shell find src -path src/vendor -prune -o \( -name '*.c' -o -name '*.h' \) -print) tools/check_headers.c tools/check_docs.c \
            tools/settings_check.c

.PHONY: fmt
fmt:
	clang-format -i $(FMT_SRCS)

.PHONY: fmt-check
fmt-check:
	clang-format --dry-run -Werror $(FMT_SRCS)

CLANGD          ?= clangd
CLANGD_SRCS      = $(if $(FILE),$(FILE),$(GRABIT_SRCS))

$(BUILDDIR)/ccdb.stamp: force-version
	@mkdir -p $(@D); printf '%s\n%s\n' '$(CFLAGS)' '$(GRABIT_SRCS)' > $@.tmp
	@cmp -s $@.tmp $@ || mv -f $@.tmp $@; rm -f $@.tmp

compile_commands.json: $(BUILDDIR)/ccdb.stamp
	@command -v bear >/dev/null 2>&1 || { \
		echo "bear not found; needed to generate compile_commands.json" >&2; exit 1; }
	bear -- $(MAKE) -B all

.PHONY: clangd-check
clangd-check: compile_commands.json
	@command -v $(CLANGD) >/dev/null 2>&1 || { echo "$(CLANGD) not found" >&2; exit 1; }
	@rc=0; for f in $(CLANGD_SRCS); do \
		out=$$($(CLANGD) --check=$$f --check-lines=1-1 2>&1); \
		n=$$(printf '%s\n' "$$out" | sed -n 's/.*All checks completed, \([0-9]\{1,\}\) error.*/\1/p'); \
		if [ -z "$$n" ]; then \
			echo "$$f: clangd produced no verdict"; rc=1; \
		elif [ "$$n" != 0 ]; then \
			echo "$$f: $$n error(s); open it in your editor for the messages"; rc=1; \
		fi; \
	done; \
	if [ $$rc = 0 ]; then echo "clangd: no errors in $(words $(CLANGD_SRCS)) files"; fi; \
	exit $$rc

SAN_BUILDDIR := build-san
SAN_OBJS     := $(GRABIT_SRCS:%.c=$(SAN_BUILDDIR)/%.o)
SAN_VOBJS    := $(GRABIT_VENDOR_SRCS:%.c=$(SAN_BUILDDIR)/%.o)
SAN_DEPS     := $(SAN_OBJS:.o=.d)
SAN_BIN      := $(SAN_BUILDDIR)/grabit
SAN_FLAGS    := -O0 -g3 -fsanitize=address,undefined -fno-omit-frame-pointer
SAN_CFLAGS    = $(filter-out -D_FORTIFY_SOURCE=2,$(CFLAGS))

$(SAN_BIN): $(SAN_OBJS) $(SAN_VOBJS) $(WL_PROTO_OBJS)
	@mkdir -p $(@D)
	$(CC) $(SAN_CFLAGS) $(SAN_FLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(SAN_BUILDDIR)/src/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(SAN_CFLAGS) $(SAN_FLAGS) -c -o $@ $<

$(SAN_BUILDDIR)/src/vendor/%.o: src/vendor/%.c
	@mkdir -p $(@D)
	$(CC) $(filter-out $(VENDOR_WARN_OFF),$(SAN_CFLAGS)) -Wno-sign-compare $(SAN_FLAGS) -c -o $@ $<

$(SAN_OBJS): | $(WL_PROTO_HEADERS) $(BUILDDIR)/version.h

.PHONY: sanitize
sanitize: $(SAN_BIN)

-include $(SAN_DEPS)

.PHONY: install
install: $(GRABIT_BIN)
	install -Dm755 $(GRABIT_BIN) $(DESTDIR)$(PREFIX)/bin/$(NAME)
	install -Dm644 man/$(NAME).1 $(DESTDIR)$(MANDIR)/man1/$(NAME).1
	sed 's|@BINDIR@|$(PREFIX)/bin|g' $(NAME).desktop | install -Dm644 /dev/stdin $(DESTDIR)$(PREFIX)/share/applications/$(NAME).desktop

.PHONY: clean
clean:
	rm -rf $(BUILDDIR) $(SAN_BUILDDIR)

-include $(DEPS)
