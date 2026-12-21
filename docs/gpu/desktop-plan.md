# The desktop: display server, toolkit, panel, and a path for Firefox (plan E4)

Status: **plan**, 2026-12-21, from Matt's decisions of the same day. It builds on `docs/gpu/display-server-draft.md`
(the shape, the glass, video), which stays the reasoning; this note is what gets built, in what order.

## 1. What Matt decided (2026-12-21)

- **Start the UI**: a desktop, a panel and a basic windowing framework.
- **Firefox must link against it**, as the main browser. Firefox on Linux draws through GTK3, so: **our own
  `libwayland-client`**, speaking to our server over shared memory instead of a socket. GTK's Wayland backend and
  Firefox stay unmodified; SDL and Qt programs come along.
- **X2.1: our own small C toolkit**, not the BeOS API. The desktop and panel are written in it.
- From before: local only, no sockets, shared memory; this board only; 2D-first, low level (C at -O3, assembly where a
  measured loop wins); the translucent glass look (Mica-style glass from the pre-blurred wallpaper, and Matt's live lens:
  a 64 px patch from under the window, blurred, frosted, scaled).

## 2. The pieces

| Piece | Where | What |
|---|---|---|
| `canvas` | `userland/ui/canvas` | the CPU raster: premultiplied ARGB8888, fill, blend, rounded rectangles, soft shadows, box blur, the lens patch, scaled blit, text. Every inner loop benchmarked on the U74 |
| `displayd` | `userland/ui/displayd` | the display server: owns the screen, windows and their z-order, damage, composition, the cursor, input, focus. The screen is `/dev/fb0` first, then card1 with the DC8200's planes |
| desktop and panel | `userland/ui/desktop` | the wallpaper (blurred once, for Mica glass), the panel (a launcher, the windows, the clock, the volume) |
| `libui` | `userland/ui/libui` | the toolkit for programs: application, window, view, events, a few widgets, drawing through `canvas` into the window's surface |
| window protocol | `displayd` and `libui` | two rings per connection in a named shared area (X1.4), futex wakes; a window's pixels in an area of its own. Nothing travels but a few words a message |
| `libwayland-client` | `userland/ui/wayland` | Wayland's client library over the same transport; `displayd` serves the core protocols (`wl_compositor`, `wl_shm`, `xdg_shell`, `wl_seat`, later `linux-dmabuf`) |
| GTK3 and its stack | `third_party` builds | glib, cairo, pango, harfbuzz, freetype, fontconfig, GTK3 with its Wayland backend, for musl riscv64 |
| Firefox | `third_party` build | riscv64 musl, its GTK3 Wayland path; MPL-2.0 |

## 3. Order, and why

1. **`canvas` first**, on the host with tests and on the board with benchmarks: everything else draws through it, and
   the draft's §7 asks for numbers before a design is frozen.
2. **`displayd` on `/dev/fb0`**, with its own windows only: wallpaper, panel, cursor, a few demo windows with glass,
   moved by a script. Seen remotely through `vncd`'s view (a screenshot by `vncprobe`), and by Matt at the board later.
3. **Input**: `vncd` passes a VNC viewer's pointer and keys to `displayd`, so the desktop is usable remotely; USB
   keyboard and mouse (xHCI interrupt transfers and HID boot protocol) follow, checked at the board.
4. **The window protocol** over named areas (needs X1.4): a separate program opens a window with `libui`.
5. **card1 and planes**: the cursor on its plane, windows on overlay planes where they fit, the GPU composition path
   (E2.3) for the rest.
6. **`libwayland-client` over areas**, and the core protocols in `displayd`: a Wayland test client shows a window.
7. **GTK3** on top: `gtk3-demo` shows a window.
8. **Firefox** shows a page.

## 4. Decisions still open (for Matt)

1. **The font.** Text needs a rasteriser and a typeface. Proposed: `stb_truetype` (public domain or MIT, a single
   file) and a typeface whose licence allows bundling. The candidates are Inter or Noto Sans (SIL OFL 1.1, a font
   licence, not a code licence) and the Go fonts (BSD-3-Clause). OFL fonts are what most systems ship. Which licence
   is acceptable for RIO's root filesystem?
2. **Decorations**: drawn by the server (title bar, close button, glass frame), so every window looks alike and a hung
   program can still be moved and closed. GTK draws its own on Wayland unless the server offers `xdg-decoration`, which
   we would.
3. The screen today is 1280×720 (`minikern.hdmi=1280x720`). Is the target monitor 1080p?

## 4a. As decided (Matt approved this plan in the panel, 2026-12-21, with no comment)

- **Decorations: drawn by the server**, as proposed (displayd's `chrome`).
- **The screen stays 1280×720** until Matt names another monitor.
- **The font: the Go fonts (BSD-3-Clause), rasterised by `stb_truetype` (its MIT option).** The approval left the
  licence question open, so the most permissive of the proposed choices is taken: a code-style licence like RIO's own.
  An OFL typeface (Inter, Noto) can replace it on Matt's word, with nothing else changing.

## 5. Verification

- `canvas`: host tests compare against reference images computed in the test (exact for fills and blends, bounded
  error for blur and scaling), and the U74's numbers in `refs/ui/`.
- `displayd`: screenshots through `vncprobe` into `refs/ui/`, a frame-time log, and the Go gate green while it runs.
  What a person must see at the board goes into the panel's at-board section.
