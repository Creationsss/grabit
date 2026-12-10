# grabit options

every config key is here; command-line flags are in `man grabit`.

## configuration

```sh
grabit settings               # settings ui; `grabit settings <page or search>` opens one page
grabit set                    # list keys
grabit set <key>              # show a key's values and default
grabit set <key> <value>      # write (validated); <key>=<value> works too
grabit set <key> -            # read the value from stdin (keeps tokens out of shell history)
grabit get [<key>]            # dump the config, or one key
grabit unset <key>
grabit help [<topic>]
```

config lives at `~/.config/grabit/config.toml` (or `$XDG_CONFIG_HOME`) and is only written by `set`, `unset` and the settings window. files in `~/.config/grabit/config.d/*.toml` (name order), then each file in `GRABIT_CONFIG` (colon-separated), are applied on top and never written; a later file wins. thumbnails and plugin caches go in `~/.cache/grabit/`.

grabit remembers the last `edit.color`, `edit.width`, `edit.tool`, `edit.swatches`, `edit.toolbar_pos`, `region.last`, `gui.settings_size` and `gui.settings_page` in `~/.local/state/grabit/state.toml`, which wins over config. `save_state = false` turns that off.

### auth tokens

per service, in the config or (better) the environment:

```sh
grabit set services.zipline.auth "<token>"
export GRABIT_ZIPLINE_AUTH="$(pass show grabit/zipline)"
```

zipline also needs `services.zipline.domain`. nest takes an optional `services.nest.folder` (uuid). `grabit upload test [<service>]` uploads a test image to check a token, then deletes it on zipline and .sxcu uploaders with a `DeletionURL` (elsewhere it stays up).

### zipline

large uploads can go in chunks through `/api/upload/partial` (useful behind cloudflare's 100MB limit): `--chunked` for one run, or `services.zipline.chunked true` and `services.zipline.chunk_size` (MiB, default 25, 1-95). a 413 is retried in chunks automatically.

per-upload headers go under `services.zipline.headers.<name>`:

| header | accepted values |
|---|---|
| `x-zipline-format` | `random`, `date`, `uuid`, `name`, `gfycat` (default `name`, keeps grabit's filename) |
| `x-zipline-image-compression-percent` | 0-100 |
| `x-zipline-image-compression-type` | `jpg`, `png`, `webp`, `jxl` |
| `x-zipline-password` | string |
| `x-zipline-max-views` | non-negative integer |
| `x-zipline-no-json` | `true` only |
| `x-zipline-original-name` | `true` only |
| `x-zipline-folder` | folder id |
| `x-zipline-filename` | string |
| `x-zipline-domain` | string |
| `x-zipline-file-extension` | string |
| `x-zipline-deletes-at` | duration (e.g. `1d`, `30m`) |

### sharex (.sxcu) uploaders

```sh
grabit sxcu add ~/Downloads/myhost.sxcu   # --force replaces
grabit sxcu list
grabit sxcu show <name>                   # --show-secrets unmasks auth
grabit sxcu remove <name> [--yes]
grabit --<name>                           # screenshot + upload, like a built-in
```

uploaders live in `~/.config/grabit/uploaders/` with their auth in the file's `Headers`. supported fields: `Name`, `RequestURL`, `RequestMethod`, `Body`, `FileFormName`, `Headers`, `Parameters`, `Arguments`, `Data`, `URL`, `DeletionURL`, `ThumbnailURL`, `ErrorMessage`, `RegexList`.

placeholders: `{filename}`, `{base64:...}`, `{random:a|b}`, `{select:a|b}`, `{response}`, `{responseurl}`, `{json:path.to[0].field}`, `{regex:pattern|group}`, `{header:Name}`. `{input}` and `{prompt:...}` use their default, since grabit never prompts.

### top-level keys

| key | type | notes |
|---|---|---|
| `default_action` | enum | `copy`/`upload`/`save`/`pin` (default `copy`) |
| `service` | string | upload target for `-u`: a built-in or an sxcu name |
| `notifications` | bool | desktop notifications (default `true`); failures always show |
| `log.enabled` | bool | also log to `$XDG_RUNTIME_DIR/grabit.log` (default `true`) |
| `also_save` | bool | keep a file when copying or uploading (default `false`) |
| `save_state` | bool | use `state.toml` (default `true`) |
| `save_dir` | string | where captures go (absolute or `~/`); else `XDG_PICTURES_DIR`/`XDG_VIDEOS_DIR`, else `~/Pictures`/`~/Videos` |
| `filename` | string | see filename templates |
| `filename_preset` | enum | `date`/`random`/`uuid`/`timestamp` |
| `format` | enum | `png`/`jpeg`/`webp` (default `png`) |

### capture

| key | default | notes |
|---|---|---|
| `capture.backend` | `auto` | `wlr`, `ext` or `kwin` (KWin's ScreenShot2, needs `make install` and a re-login); GNOME has no screenshot path |
| `capture.hdr` | `false` | keep hdr as a 16-bit png instead of tone mapping to srgb (plain png of one monitor with no edits, rounded corners or preview card; needs `color-management-v1`) |
| `capture.delay_secs` | `0` | wait before capturing (max 3600) |
| `capture.cursor` | `true` | include the pointer in screenshots |

### region selector

| key | default | notes |
|---|---|---|
| `region.window_snap` | `true` | click a window to capture it (needs compositor ipc; niri only reports floating windows) |
| `region.window_radius` | `auto` | round window captures: `auto` follows hyprland, or `0`..`100` |
| `region.window_borders` | `false` | include the window border (hyprland, aqueous) |
| `region.snap_ignore` | `""` | comma-separated classes or app_ids snapping looks through; on hyprland also layer namespaces and windows tagged `grabit-ignore` |
| `region.snap_animation` | `false` | slide the snap highlight between windows |
| `region.show_coords` | `false` | show the cursor position |
| `region.magnifier_edits` | `true` | show annotations in the magnifier |
| `region.confirm` | `false` | keep the selection adjustable until Enter, Ctrl+s or a double-click inside it |
| `region.repeat_last` | `false` | always reuse the last region, like `-L` |
| `region.last` | | state |

### gui

| key | default | notes |
|---|---|---|
| `gui.radius` | `0` | corner radius of grabit's own windows: `0`, `auto` (hyprland) or pixels |
| `gui.settings_page` | | state |
| `gui.settings_size` | | state |

### keybinds

a binding is a comma-separated list of xkb key names with optional `Ctrl+`/`Shift+`/`Alt+`/`Super+`, or `mouse:<button>` (`left`, `right`, `middle`, `back`, `forward`, `side`, `extra`, or an evdev code). mouse buttons only work for `keys.confirm` and `keys.cancel`; left click always draws.

| key | default | action |
|---|---|---|
| `keys.confirm` | `Enter, Ctrl+s` | capture the selection |
| `keys.cancel` | `Escape, Ctrl+w, Ctrl+q, mouse:right` | cancel, or abort a drag or text entry |
| `keys.select_all` | `Ctrl+a` | select the monitor under the cursor |
| `keys.undo` | `u, Ctrl+z` | |
| `keys.redo` | `Ctrl+y, Ctrl+Shift+z` | |
| `keys.delete` | `Delete, BackSpace` | delete the selected annotations |
| `keys.magnifier` | `Alt_L, Alt_R` | hold for a pixel loupe |
| `keys.pop_out` | `w` | move the overlay edit into a window |
| `keys.text_select` | `g` | select and copy text in the selection |
| `keys.zoom_in` / `keys.zoom_out` | `Ctrl+plus, Ctrl+equal` / `Ctrl+minus` | editor window zoom |
| `keys.zoom_fit` / `keys.zoom_actual` | `Ctrl+0` / `Ctrl+1` | fit, or 100% |
| `keys.edit_mode` | `s` | move/resize tool |
| `keys.region_mode` | `q` | back to region select |
| `keys.nudge_left` / `keys.nudge_right` / `keys.nudge_up` / `keys.nudge_down` | `Left` etc. | move a locked selection; Shift resizes, holding speeds up |
| `keys.tool.<name>` | `p, 1` ... `e, 9` | pick a tool |

`grabit set keys.confirm --watch` records bindings live (use it for odd mouse buttons), and `--reset` restores the default.

### encoders

| key | default | notes |
|---|---|---|
| `png.level` | `1` | zlib level 0-9 |
| `jpeg.quality` | `90` | 1-100 |
| `webp.quality` | `85` | 0-100 |
| `webp.lossless` | `false` | |

## recording

```sh
grabit --record               # start; run again to stop
grabit --pause                # pause or resume (also SIGUSR1)
grabit --record --no-upload
```

wlroots compositors record through `wlr-screencopy` / `ext-image-copy`. KDE (`zkde_screencast_unstable_v1`) and GNOME (mutter's screencast d-bus api) need a `libpipewire-0.3` build; KDE also needs `make install` so KWin grants access, and GNOME has no region selector (use `-F` or `-L`).

a recording uploads when `default_action = upload` or a service flag is given (`grabit --record --zipline`). a bar by the region has pause, stop and discard, and left-clicking the tray icon stops. paused time is cut from the file, which is kept after an upload only with `also_save`.

| key | default | notes |
|---|---|---|
| `recording.fps` | 30 | 1-120 |
| `recording.format` | `mp4` | `mp4`, `webm` or `gif` |
| `recording.crf` | 23 | 0-51, lower is better (mp4/webm) |
| `recording.preset` | `fast` | `ultrafast` ... `veryslow` (mp4) |
| `recording.tune` | (none) | x264 tune (mp4) |
| `recording.pix_fmt` | `yuv420p` | `yuv420p`, `yuv422p`, `yuv444p`, `yuv420p10le` |
| `recording.cursor` | `true` | |
| `recording.tray` | `true` | tray icon while recording |
| `recording.show_dimensions` | `true` | size badge on the region border |
| `recording.max_size_mb` | (none) | re-encode when larger (mp4) |
| `recording.ffmpeg` | `ffmpeg` | |

## tray

run `grabit --tray` again to stop it. left click captures a region.

| key | default | notes |
|---|---|---|
| `tray.icon` | `hand` | an icon name, or a `.png` / `.svg` path |

## sound

| key | default | notes |
|---|---|---|
| `sound.enabled` | `false` | shutter sound on capture |
| `sound.player` | (auto) | `pw-play`, `paplay`, `play` or `aplay` |
| `sound.file` | (auto) | the freedesktop camera-shutter sound |

## pin

`grabit --pin` pins a region where it was grabbed. pins are click-through; `--grab` makes them draggable, `--release` undoes it and `--close-all` closes them. on hyprland a hold-bind works well:

```
bindrn = SUPER SHIFT, mouse:272, exec, grabit --grab
bindrn = SUPER SHIFT, mouse:272, release, exec, grabit --release
```

## ocr

`grabit --tesseract` copies the text of a region. it needs `tesseract` and your language's traineddata.

| key | default | notes |
|---|---|---|
| `ocr.tesseract` | `tesseract-ocr`, then `tesseract` | |
| `ocr.lang` | `eng` | combine with `+`, e.g. `eng+deu` |

### translate

`--tesseract --translate[=<lang>]` copies the translation instead (the raw text if it fails).

> **privacy:** translating sends your screen text to the backend: google for `trans`, your `translate.url` for `libretranslate`, deepl for `deepl`.

| key | default | notes |
|---|---|---|
| `translate.target` | `en` | the source is detected |
| `translate.backend` | `trans` | `trans` ([translate-shell](https://github.com/soimort/translate-shell)), `libretranslate` ([LibreTranslate](https://github.com/LibreTranslate/LibreTranslate)) or `deepl` ([DeepL API](https://developers.deepl.com)) |
| `translate.url` | (unset) | required for `libretranslate`, optional for `deepl` |
| `translate.api_key` | (unset) | required for `deepl`, sent to `libretranslate` if set |

### on-screen cards

`--tesseract --show` also shows the text on a card. `preview.enabled` shows a thumbnail after `-c`, `-u` or `-o`; clicking it opens the link or folder.

| key | default | notes |
|---|---|---|
| `text_card.dismiss_secs` | `8` | 0-600; 0 stays until replaced |
| `text_card.position` | `top-right` | `top-left`/`top-center`/`top-right`/`bottom-left`/`bottom-center`/`bottom-right`/`center` |
| `text_card.output` | (primary) | output name, e.g. `DP-1` |
| `preview.enabled` | `false` | |
| `preview.size` | `300` | width in pixels (100-800) |
| `preview.position` | `bottom-right` | as `text_card.position` |
| `preview.output` | (primary) | as `text_card.output` |
| `preview.dismiss_secs` | `5` | 0-600; 0 stays until the next capture |

## fullscreen and window

```sh
grabit -F -o                  # pick a monitor and save it
grabit --fullscreen=DP-1 -c   # by name or number; `all` stitches every monitor
grabit -w -c                  # the active window
```

`-w` crops the window from the screen on hyprland, sway, umbriel and aqueous. on niri, tiled windows use niri's `screenshot-window` (25.11+, no `-e`).

## edit

`-e` opens the editor before `-c`, `-u`, `-o`, `--pin` or `--tesseract`. it starts in region select; `q` returns there. tools: `s` move/resize, `p` pen, `m` marker, `l` line, `r` rect, `o` ellipse, `a` arrow, `b` blur, `x` pixelate, `h` spotlight, `t` text, `c` counter, `k` callout, `e` eraser. pressing `p`, `r`, `a` or `b` again cycles its group: pen/marker/line, rect/rounded rect/ellipse, arrow/freehand arrow, blur/pixelate/spotlight. the toolbar can be dragged anywhere.

Shift keeps shapes square and lines at 45°, Ctrl+drag moves the region, arrows move it (Shift+arrows resize), the wheel changes width, and Alt holds a magnifier.

### select text

`g` reads the selection with tesseract and outlines the text. drag, double-click or triple-click to select, Shift+click extends, `Ctrl+a` selects all and `Ctrl+c` copies. `Translate` shows the translation on a card. for a missed word, `Recheck area` and drag over it; `Recheck all` rereads everything. resizing the selection keeps what was already read, and `Esc` backs out one step at a time.

### editor window

`--edit-window` (or `edit.mode = window`) edits in a normal window instead of on the frozen screen; `--edit-overlay` overrides it for one run, and `w` pops an overlay edit out. Ctrl+wheel zooms, a middle drag pans, and cancel with annotations needs a second press.

| key | default | notes |
|---|---|---|
| `edit.color` | `#ff3030` | `#rrggbb`, `#rgb`, or red/yellow/green/blue/black/white |
| `edit.width` | `4` | 1-20 |
| `edit.tool` | `pen` | `pen`, `marker`, `line`, `rect`, `rounded_rect`, `ellipse`, `arrow`, `arrow_pen`, `blur`, `pixelate`, `spotlight`, `text`, `counter`, `callout`, `eraser` |
| `edit.always` | `false` | open the editor for every copy, upload, save and pin |
| `edit.mode` | `overlay` | `overlay` or `window` |
| `edit.instant_capture` | `false` | capture as soon as the region is picked |
| `edit.start_with_tool` | `false` | open in the last `edit.tool` instead of region select |
| `edit.smooth` | `false` | smooth pen, marker and eraser strokes |
| `edit.eyedropper_edits` | `true` | the eyedropper sees your annotations |
| `edit.line_style` | `solid` | `solid`, `dashed` or `dotted` |
| `edit.multi_select` | `ctrl` | modifier for multi-select: `ctrl`, `shift`, `alt` or `super` |
| `edit.swatches` | (built-in) | six comma-separated colors |
| `edit.toolbar_placement` | `top` | `top` of the monitor, or `attach` below the selection |
| `edit.toolbar_output` | (empty) | keep the toolbar on one output |
| `edit.toolbar_pos` | (empty) | state |

## filename templates

| token | expands to |
|---|---|
| `%Y %m %d %H %M %S` | date/time fields |
| `%s` | unix timestamp |
| `%L` | milliseconds |
| `%r` | 12 random alnum chars (`%r8` for 8) |
| `%u` | uuid v4 |
| `%w` | window class / app id |
| `%t` | window title |
| `%%` | literal `%` |

presets: `date` (`%Y-%m-%d-%H-%M-%S`, the default), `random` (`%r12`), `uuid` (`%u`), `timestamp` (`%s`). `--filename '<tpl>'` overrides for one run.

## history

uploads (with their delete info), saved files, recordings and OCR text go to `~/.local/state/grabit/history.jsonl`. browse them in `grabit settings` or:

```sh
grabit history                    # newest first; --ocr for OCR text, --json for scripts
grabit history copy <n>           # <n> is the number shown, or an id; add --ocr for OCR entries
grabit history open <n>
grabit history delete <n> [-y]    # from the host and disk; --host-only / --file-only
grabit history remove <n>         # just forget it
grabit history clear [--ocr|--all] [-y]   # uploads and files by default; asks unless -y
```

deleting from the host works on zipline and on .sxcu uploaders with a `DeletionURL`.

| key | default | notes |
|---|---|---|
| `history.enabled` | `true` | record uploads, saved screenshots and recordings |
| `history.ocr` | `true` | also record OCR text |
| `history.confirm_delete` | `true` | |

## plugins

see [PLUGINS.md](PLUGINS.md).

| key | default | notes |
|---|---|---|
| `plugins.confirm_remove` | `true` | ask before removing a plugin in settings |

## environment

| var | effect |
|---|---|
| `GRABIT_DEBUG=1` | debug logging, like `-d` |
| `GRABIT_CONFIG` | extra config files applied last, colon-separated |
| `GRABIT_<SERVICE>_AUTH` | per-service auth token |
| `GRABIT_LOG_FILE` | `0` turns the log file off, anything else forces it on |
| `GRABIT_CAPTURE_BACKEND` | over `capture.backend` |
| `GRABIT_CLIPBOARD_BACKEND` | `auto`/`ext`/`wlr` |
| `GRABIT_TRANSLATE_KEY` | over `translate.api_key` |
| `XCURSOR_THEME` / `XCURSOR_SIZE` | cursor theme and size |
| `TESSDATA_PREFIX` | tesseract language data |
| `NO_COLOR` | no colour in log output |
