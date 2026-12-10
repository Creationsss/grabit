# grabit plugins

a plugin is a git repo with a `manifest.toml` and a binary, either built from source (`[build]`) or downloaded (`[prebuilt]`).

## cli

```sh
grabit plugin install <git-url>          # anything git clone accepts
grabit plugin list
grabit plugin show <name>
grabit plugin update [<name>]            # one, or all
grabit plugin remove <name> [-y]         # asks first; -y is needed without a tty
grabit plugin disable|enable <name>
grabit <name> [args]                     # run it
grabit <name> --pin [args]               # run it, then pin the file named on its last stdout line
```

plugin names must match `[a-z0-9_-]+`, and built-in subcommand names (`settings`, `set`, `get`, `unset`, `sxcu`, `upload`, `history`, `plugin`, `help`) can't be used. plugins install into `~/.config/grabit/plugins/<name>/` (`name` from the manifest); `remove` leaves `~/.cache/grabit/plugins/<name>/`.

## manifest.toml

```toml
name = "myplugin"
description = "shown by grabit plugin show"
homepage = "https://..."

[build]
cmd = "make"                             # run with /bin/sh -c in the plugin dir
binary = "build/myplugin"                # relative to the plugin dir, no ..

[prebuilt]                               # wins over [build] when both are set
url = "https://example.com/myplugin-x86_64"
sha256 = "<hex>"                         # required

[update]
check_every_hours = 24                   # default 24, 0 disables
branch = "main"                          # used by update; install clones the default branch

[capture]
auto = true

[actions.foo]                            # shown by grabit plugin show
description = "extra subcommand"
```

prebuilt urls must be https, can't point at private or loopback addresses, and the download must match `sha256`.

## updates

`grabit plugin update` pulls and rebuilds git plugins. prebuilt plugins stay pinned to the url and `sha256` they were installed with, so `update` only refetches that same file; to take a new release, remove and install again. when you run a prebuilt plugin, it checks in the background at most every `check_every_hours` (log in `.update.log` in its dir). git plugins never build unattended: grabit prints a hint to run `grabit plugin update <name>` instead.

## capture.auto

with `capture.auto = true`, grabit takes a screenshot (like `grabit -o`) and passes its path as the first argument, unless you passed a positional argument yourself. `--capture` and `--no-capture` force it either way and are not forwarded, with or without `--pin`.

## environment

| var | meaning |
|---|---|
| `GRABIT_BIN` | path to the running grabit |
| `GRABIT_PLUGIN_NAME` | plugin name |
| `GRABIT_PLUGIN_DIR` | install dir (manifest and bundled data) |
| `GRABIT_CACHE_DIR` | per-plugin cache dir |

## helper header

`include/grabit-plugin.h` is an optional header-only helper for C plugins (libc only); vendor it:

```c
#include "grabit-plugin.h"

int main(void) {
    char *path = grabit_plugin_capture();   // runs `grabit -o`, returns the saved path
    if (!path) return 1;
    grabit_plugin_pin(path);                // execs `grabit --pin -f <path>`
    free(path);
    return 1;
}
```

`grabit_plugin_bin()`, `grabit_plugin_dir()`, `grabit_plugin_cache_dir()` and `grabit_plugin_name()` read the env vars above, with fallbacks.
