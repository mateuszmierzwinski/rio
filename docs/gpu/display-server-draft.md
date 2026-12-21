# RIO display server — first draft (for E2.3, and the X2.1 decision)

Status: **draft for discussion with Matt**, 2026-12-21. Nothing here is decided. E2.3 ("Vulkan compositor") waits on
X2.1 (BeOS-style API or our own), and this note is meant to make that decision easier, not to make it.

## 1. What is asked of it

- Low-power 2D: text, rectangles, lines, gradients, images, clipping — the way Direct2D gave Windows a 2D API without
  dragging a whole 3D pipeline into every program.
- 3D in a window, and full screen: Vulkan (Mesa's PowerVR driver, E2.2), GL through Zink later (E2.4).
- Simple. Not X11 (a 1987 protocol with forty years of extensions), not a proprietary model.
- **Local only** (Matt, 2026-12-21): this machine and nothing else. No network transparency, no IP, no sockets.
  Programs and the server meet in shared memory.
- **One board, one chip** (Matt, 2026-12-21): RIO targets the StarFive VisionFive 2 and its JH7110 only. No portability
  layer, no generic back end "for other hardware": every hot path is written for the U74 cores, the PowerVR BXE-4-32
  and the DC8200, and measured on them.

What we have to build on (measured, not assumed):

| Piece | State |
|---|---|
| Display card `/dev/dri/card1` | atomic KMS: one primary plane, events, sync files, master (E2.7–E2.9) |
| Zero-copy scanout | a Vulkan swapchain's image is shown with no copy, 60.0/s (E2.2) |
| GPU | PowerVR BXE-4-32 through Mesa's Vulkan; waking it costs power (it sleeps after 2 s idle) |
| DC8200 controller | primary plane in use; the controller has more planes (overlay, cursor) we have not brought up |
| Shared memory | areas (K2): create, clone, share by id — BeOS's model, already in the kernel |
| Messaging | ports with handle passing are planned (X1.3), not built |
| CPU | four U74 cores at 1.5 GHz: slow for full-screen software composition at 1080p60 |

## 2. How the systems we can learn from do it

### BeOS (and Haiku, which is MIT-licensed and so may be ported)

- **app_server**: one server process owns the screen. Programs link the Interface Kit (`BApplication`, `BWindow`,
  `BView`).
- **Pervasive threads**: every `BWindow` has its own thread in the program and a matching thread in the server, so
  one slow window never blocks another — the thing BeOS was known for.
- **Server-side drawing**: a view sends drawing *commands* (`FillRect`, `StrokeLine`, `DrawString`, `DrawBitmap`)
  over a port, batched; the server rasterises them into the frame buffer, clipped to the window's visible region.
- **Bitmaps in shared areas**: a `BBitmap` lives in an area both sides map, so images and offscreen drawing cost no
  copies through the port.
- **Accelerants**: the graphics driver's user-space half, loaded into app_server, with 2D hooks — screen-to-screen
  blit, fill rectangle, invert rectangle, overlay, cursor — and mode setting. 2D acceleration without any 3D stack.
- **No compositor**: windows draw straight to the screen and redraw on expose. Cheap in memory and power;
  no transparency, no tear-free moves, and a slow program shows its damage.
- **Escape hatches**: `BDirectWindow` gives a game the frame buffer under its window with the clipping list;
  `BWindowScreen` the whole screen; `BGLView` OpenGL in a view (Mesa in Haiku).

### The modern designs

- **Wayland**: client-side drawing. A program renders its whole window into a buffer (shared memory or a GPU dma-buf)
  and hands it over; the compositor only composites — on the GPU, or by putting a buffer on a display plane. The
  protocol is small; 2D is the program's library (cairo, Skia).
- **Android SurfaceFlinger + Hardware Composer**: the same, plus a driver that decides per frame which buffers go on
  display planes and which the GPU must compose. Planes are what make it low power: video and the topmost window are
  scanned out directly, and the GPU stays asleep.
- **macOS WindowServer**: client-side drawing into backing stores; the server composites on the GPU; Core Animation
  layers are composited server-side, so animation needs no redraw from the program.
- **Plan 9 rio / devdraw**: server-side 2D drawing ops, very small. Shows how little a 2D protocol needs.

## 3. What follows for us

Three questions decide the shape.

**Who draws: server or client?** Server-side drawing (BeOS) keeps programs tiny and lets one place accelerate 2D. But
the server becomes a rasteriser every program queues behind, and 3D has to escape it anyway. Client-side drawing
(Wayland, macOS) scales across our four cores and treats 2D and 3D alike: each is a buffer. **Proposal: client-side
drawing into shared buffers, server-side composition** — with the BeOS *API* on top if X2.1 says so, because the API
and the drawing location are separable (a `BView` can rasterise in the program into its window's area).

**Composite or not?** Without composition (BeOS) costs least when nothing moves, but our CPU cannot redraw exposed
1080p regions fast, and tearing shows. With composition on the GPU, every change wakes the GPU. **Proposal: composite
only what changed, and use display planes first** — a full-screen or topmost surface goes straight onto a plane (as
E2.2 already does) and the GPU stays asleep; the GPU composes only when windows overlap and change.

**What is "2D acceleration" here?** Our GPU has no separate 2D blitter; the DC8200 has planes. The cheap paths are:

1. **CPU rasterisation of the damaged part only** (text, UI), into the window's buffer: no GPU wake at all. This is
   most of a desktop's frames.
2. **Display planes** for moving whole surfaces (cursor, video, a full-screen program): free.
3. **GPU (Vulkan) for composition and for heavy 2D** (large blits, scaling, blur, many layers), through a small 2D
   library of our own on Vulkan — quads, textured blits, glyph atlases — not an OpenGL stack. This is the
   Direct2D-on-Direct3D idea with Vulkan underneath.

## 4. A first shape (to argue about)

```
 program ──(2D lib: CPU raster, or Vulkan)──▶ its surface buffer (area / dma-buf)
    │                                              │
    └── port: create window, damage, input ◀──┐    │ handle, never a copy
                                              │    ▼
                       display server: windows, regions, focus, input
                          ├─ plane assigner: which surfaces go on DC8200 planes
                          ├─ compositor (Vulkan): the rest, damaged areas only
                          └─ card1: atomic commit per vsync, fences
```

- **Surfaces** are areas (CPU-drawn) or dma-bufs (GPU-drawn), double-buffered, with a fence per buffer.
- **Transport: shared memory, nothing else on the data path.** Each connection is an area both sides map, holding
  two single-producer rings (program→server: create/destroy window, attach buffer + damage rectangles; server→program:
  input events, frame callbacks, "buffer released"). A ring entry is a few words; pixels never travel, they stay in the
  surface's own area or dma-buf. Waking the other side is a futex on the ring's counter (in the kernel today), so an
  idle connection costs nothing and a busy one costs no system call per message.
- **What the kernel must mediate** is only what shared memory cannot do safely: handing a surface buffer (an area id or
  a dma-buf descriptor) to the server, and knowing who the peer is. That is ports with handle passing (X1.3), or a
  smaller special-purpose call until then — not sockets.
- **Frame callbacks**: the program draws once per vsync it is told about, never faster.
- **One thread per window in the server** (BeOS's lesson): a stuck program never freezes the desktop.
- **3D**: a program renders with Vulkan into its surface's dma-buf; a full-screen one gets a plane and the server
  steps aside (zero copy, as E2.2 measured).
- **2D library** (`libdraw`?): one API, two back ends — CPU (damage-sized work, no GPU wake) and Vulkan (batched
  quads, atlases). The program, or the library's heuristic, picks per frame.

## 5. What has to exist first

- A way to hand a buffer to the server with its owner known: ports with handle passing (X1.3), or a minimal call for
  it first. The rings themselves need only areas and futexes, which exist.
- The DC8200's other planes in card1 (overlay, cursor), with KMS properties for position and z-order, checked against
  Linux's VeriSilicon DRM driver behaviour on the oracle where possible.
- Input: keyboard and mouse events into the server (evdev-like nodes).
- Fences from the GPU to card1's in-fence (in place, E2.9).

## 6. Questions for Matt

1. X2.1: the BeOS API (Haiku's Interface Kit is MIT, so it can be ported) on top of this shape, or an API of our own?
2. Client-side drawing with server composition, as proposed — or BeOS's server-side drawing?
3. Is power the first criterion (planes and CPU damage drawing first, GPU only when needed)?
4. Window decorations: drawn by the server (BeOS, X11 window managers) or by the program (Wayland's default)?
5. Scope of the first milestone: one window and a cursor on planes, or overlapping windows composited from day one?

## 7. Translucent, glossy UI on this chip (Matt, 2026-12-21: 2D-accelerated composition, low level, -O3/assembly)

The target look: frosted-glass windows over a wallpaper, a translucent taskbar, live meters, smooth animation.

### What "2D acceleration" can mean on the JH7110

| Engine | What it does | Cost | Notes |
|---|---|---|---|
| DC8200 display controller | stacks its planes at scanout time, with per-plane alpha and position | **free**: no memory traffic beyond scanout | the cheapest compositor there is; plane count and blend modes still to be read from StarFive's docs and Linux's driver (we use one plane today) |
| PowerVR BXE-4-32 (Vulkan) | blending, blur, scaling, rounded corners, shadows: fragment work | wakes the GPU; very fast once awake | there is no separate 2D blitter: Direct2D itself is shaders on Direct3D, and here it would be shaders on Vulkan, with no GL stack |
| U74 CPU | anything, in C or assembly | slow for whole frames: no vector unit (RV64GC), memory-bound | good for small damaged rectangles (text, a meter), bad for a 1080p blur |

So a BeOS-style "accelerant" is still the right idea: a 2D interface the server calls (fill, blit, blend, blur a region,
scaled blit). On this chip it has three back ends behind it, chosen per operation: planes, then GPU, then CPU.

### Where the cost of glass goes, and the cheap way to get it

- **Live blur of whatever is behind a window** (Windows' Acrylic) re-blurs on every change underneath. A 1080p blur on
  the CPU is far too slow (8 MB per pass, no SIMD); on the GPU it is affordable, but it keeps the GPU awake.
- **Blur of the wallpaper only** (Windows 11's Mica, designed for low power) is blurred **once**, when the wallpaper
  changes. A glass window then *samples* the pre-blurred wallpaper under it and tints it: a copy, not a blur. Moving the
  window re-samples. Your mockup is this case almost everywhere, since the windows float over the wallpaper.
- **Proposal: Mica-style glass by default**, with true live blur only where asked (the taskbar over a moving window, say),
  computed only for damaged rectangles, and only on the GPU.

### What happens per frame

1. **Nothing changed**: no work at all. The controller scans out the last frame, and the GPU sleeps.
2. **The cursor moves**: the cursor plane's position register changes. No composition.
3. **A meter or a line of text changes**: the program redraws that rectangle (CPU, tiny). The server composites that
   rectangle only (CPU for one small blend, or the GPU if it is awake anyway).
4. **A window moves or animates**: if it can be given a plane, its position and alpha change and nothing is drawn.
   Otherwise the GPU composites the damaged rectangles, with glass sampled from the pre-blurred wallpaper.
5. **A 3D program, full screen or topmost**: its own buffer goes onto a plane (E2.2: no copy, 60.0/s).

### "Low level, hyper performant" — where it pays

- **Latency** comes from the path, not the language: input → program → server → commit → vsync. Each hop has to be
  bounded, and the kernel's long lock holds were the first thing to fall (K4: the longest went from 61 ms to about 5).
  Programs wake on futexes in shared memory, so a message is no system call.
- **The GPU's heavy work** is shaders (GLSL → SPIR-V, compiled by Mesa for the USC); a small, fixed set of them,
  tuned and measured on this core. Hand-written USC assembly is possible but brittle across driver versions.
- **The CPU's inner loops** (fill, blend, copy, glyph blits, the Mica sample-and-tint) are in C at -O3, built for exactly
  `-mcpu=sifive-u74`, with RISC-V assembly where a measured loop wins: wide `ld`/`sd` copies, unrolled blends, cache-line
  aware fills. With no vector unit, the wins are in memory access patterns more than instruction tricks. Whether the U74
  here has the bit-manipulation extensions (Zba/Zbb) is to be checked; `kernel/CLAUDE.md` records plain RV64GC.
- **No layers between program and pixels**: no toolkit-on-toolkit. Programs draw with one small library onto their
  own buffers.

### Numbers before a design is frozen (proposed first step)

The board can answer these in a day, and the design should follow the numbers rather than the other way round:

1. CPU: fill, alpha-blend and copy throughput at 1080p and for small rectangles, C -O3 against hand-tuned assembly.
2. GPU: composite N translucent 1080p layers, with and without a blur pass, through Vulkan. Milliseconds per frame,
   and the cost of a GPU wake from sleep (the driver sleeps it after 2 s idle).
3. DC8200: how many planes, which formats, per-pixel and per-plane alpha, scaling. From StarFive's documentation and
   Linux's driver on the oracle.
4. Thermal: the sensor (`/proc/thermal`) and the governor's frequency during each of the above, as the power proxy we
   have.

## 8. Live lens glass (Matt's GlassUI pipeline, 2026-12-21)

Matt's GlassUI Framework did live glass from a **small cut** of what is under the window, not from all of it:

1. cut a patch from the centre of what lies behind the window, 64 px on its long side, the short side in the
   window's proportion (no deformation);
2. scale it to the window's size (which is also a lens: the view under the window, magnified);
3. blur dramatically (20 px at window size);
4. frost: whiten and grey it a little (simple colour arithmetic, a "stearin glass" look);
5. draw it as the window's background, the window's content over it.

**Why it fits this chip: almost all of the cost disappears if steps 2 and 3 swap.** A 20 px blur on a window that is
10× the patch's size is a 2 px blur on the 64 px patch. The patch is 64 × 64 = 4,096 pixels (16 KiB), so:

| Step | Where | Rough cost (estimates, to be measured) |
|---|---|---|
| cut the patch | read 16 KiB of the frame below | tens of µs, even from uncached memory |
| blur at patch size (2–3 box passes, about a Gaussian) | CPU, C -O3 | tens of µs |
| frost (whiten, grey) | CPU, same pass as the blur's last | nothing extra |
| scale to the window | **the compositor's own sampling**: the GPU's bilinear filter while it blends the window, or a DC8200 plane's scaler if it has one | free inside composition; a CPU bilinear upscale of a 600 × 400 window would be a few ms, so not there |

So the glass costs **a 16 KiB read and a few tens of microseconds of CPU** per update, plus a texture the compositor
samples anyway. The upscale of a blurred patch is smooth by nature. A light extra blur at patch size hides the
bilinear "diamond" pattern a large magnification shows.

**What makes it live, and when it has to be redone:**

- Only when the patch's source changes: the server knows the damaged rectangles of everything below a window, so a
  glass window recomputes its patch only when damage intersects its source rectangle. A still desktop costs nothing.
- When the window moves, the patch moves with it, and the lens slides over the scene: the "real live view" feeling.
- The patch must come from the picture *below* the window, not including it: the server takes it while composing bottom
  up, before that window is drawn. If the window is on a plane of its own, the picture below is the planes under it.
- Several glass windows over each other each take their patch from what is below them, in order: a cheap chain, since
  each patch is 16 KiB.

**Open questions this raises:**

- Patch size per window: a fixed 64 on the long side, or larger for very large windows so the lens does not look too
  coarse? (Cheap either way: 128 × 128 is still 64 KiB.)
- Lens strength: the magnification follows from patch and window sizes. Should it be a style parameter (patch size)?
- The frost colours (whiten, grey, opacity) as theme values the Preferences window sets ("Glass Blur Intensity" in the
  mockup).

## 9. Video playback (Matt, 2026-12-21: will it hammer the CPU?)

Not if the chip's own engines do it. The JH7110 has a video unit beside the GPU: from memory of StarFive's documents,
a Chips&Media **WAVE511** decoder (H.264 and H.265, up to 4K60), a **WAVE420L** encoder and a JPEG codec. All of that
is to be confirmed from StarFive's datasheet and Linux's device tree before any plan rests on it.

**The zero-CPU path:**

```
 file ─▶ demux (CPU, light) ─▶ VPU decodes into NV12 frames (contiguous memory, as card1's dumb buffers)
                                       │ handle, never a copy
                                       ▼
            DC8200 overlay plane: scans NV12, scales to the window, converts YUV→RGB at scanout
            UI planes above it with alpha (controls, subtitles, glass)
```

- Per frame the CPU does the demux and hands a buffer to a plane: an atomic commit, as E2.2 does 60 times a second.
- The GPU stays asleep: no composition, no colour conversion, no scaling.
- Audio is decoded on the CPU; that is cheap (a few % of one core for AAC or Opus).
- Glass over video: the lens patch (§8) comes from the NV12 frame under the window, 64 × 64 converted to RGB per
  video frame. That is a few thousand pixels, still tens of microseconds.

**What it depends on, and what is not known yet:**

- **The DC8200's overlay planes:** whether they scan NV12 (or another YUV layout the decoder writes), and scale. Both
  are believed true of the DC8200 and must be read from StarFive's documentation and Linux's driver. If a plane cannot
  scale, the GPU scales once per frame through a Vulkan YCbCr sampler: cheap, but it wakes the GPU.
- **A decoder driver of our own** (Track C-like work): Linux's is `wave5` (V4L2). Its licence must be checked before
  anything is read from it. I recall it as dual GPL-2.0/BSD-3-Clause, which would allow a port, but that is to be
  verified, and if it is unclear the rule is to stop and ask. It needs Chips&Media's firmware, fetched and never
  committed, as the GPU's.
- **How many videos at once:** one per free overlay plane. Beyond that, the GPU composites the extra ones.

**Without the decoder** (software decoding on the U74s, which have no SIMD): fine for audio and small video. Probably
manageable at 480p. Borderline or worse for 720p H.264. Out of reach for 1080p H.265. So the decoder is
not optional for a media player that feels native.
