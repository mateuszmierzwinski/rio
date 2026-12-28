# Firefox on RIO

Firefox for the board, with windows of RIO's own: no GTK and no Wayland call shows it or feeds it.
The record of the port, and the procedure for a new Firefox release, is `docs/ui/firefox-port.md`.

| Path | What | Licence |
|---|---|---|
| `src/rio_window.{c,h}` | displayd's window protocol for one process: windows, frames, input. Free of Gecko | MIT (ours) |
| `test/rio_window_demo.c` | that client by itself: a window drawn as Firefox's compositor draws, its events printed | MIT (ours) |
| `patches/*.patch` | changes to Firefox's own files: the headless widget shown in a RIO window (`widget/headless`, 0001), the file picker (0002), WebRender on the GPU (0003), a fix to SpiderMonkey's riscv64 assembler, for 153 only (0004: `docs/ui/firefox-port.md`, "YouTube plays in real time"), the VP9 preference deciding for Media Source (0005), H.264 decoded on the board's video unit (0006), that unit's frames given to the compositor as GPU buffers, with no copy (0007), and the script engine's RISC-V back end reading values that may lie at any address a byte at a time (0008: the U74 traps an unaligned load to the firmware) | MPL-2.0, as the files they change |
| `rio.js` | RIO's defaults for Firefox's settings, installed as `browser/defaults/preferences/rio.js` | MIT (ours) |
| `rio.cfg`, `autoconfig.js` | the browser's tabs as the desktop window's own small tabs: a script Firefox runs at start (`rio.cfg` beside the program, `autoconfig.js` in `defaults/pref/`) | MIT (ours) |
| `rio-firefox` | the start script, installed beside the program; the desktop's Menu runs it | MIT (ours) |
| `build_firefox.sh` | the recipe: fetch, patch, cross-build, package. Everything it fetches goes to the gitignored `.cache/ports` | MIT (ours) |

Firefox's source is never in this repository: the recipe fetches it. A patch here holds only the changed lines
of Mozilla's files and stays under their licence, the Mozilla Public License 2.0.

Run with `MOZ_RIO=1 firefox --headless`: the headless widget is the backend, and a top-level widget gets a RIO
window. Without `MOZ_RIO` the build behaves as Firefox does.
