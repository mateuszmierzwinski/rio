# The accelerant (plan E2.15)

The desktop's 2D interface, Direct2D-style in the BeOS way (Matt, 2026-12-26): whoever draws says *what*
(`src/drawlist.h`: fills, gradients, rounded shapes, soft shadows, pictures, glyphs, clips), and one renderer
in the display server puts it on the hardware.

| Part | What it is |
|---|---|
| `src/drawlist.*` | the list: items become quads, quads sharing a texture and a clip become one draw. Pure, host-tested (`bazel test //userland/ui/accel/...`) |
| `shaders/accel.vert`, `accel.frag` | the one shader pair: a quad from the list's buffer; coverage from the distance to a rounded outline, softened over one pixel (an edge) or many (a shadow) |
| `src/accel_vk.*` | the list on the GPU with Vulkan, into the display card's own buffers (VK_KHR_display) or images of its own (`offscreen`, with a snapshot to a file) |
| `src/acceldemo_main.c` | a desktop's worth of drawing, every frame listed anew: what a frame costs |

```
bazel run //userland/ui/accel:acceldemo -- -offscreen -seconds 3 -ppm /tmp/accel.ppm     # the laptop's GPU
bazel build -c opt --platforms=//platforms:riscv64_linux_musl //userland/ui/accel:acceldemo
PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 ./acceldemo -offscreen -windows 4 -seconds 5        # the board
```

## What the board's GPU gives (2026-12-26, measured before anything was built on it)

PowerVR BXE-4-32 through Mesa 26.3.2's driver, core clock PLL2 / 3 as Linux sets it, 1280x720 offscreen:

| Scene | A frame | Frames a second |
|---|---|---|
| the wallpaper alone: one plain full-screen quad | 18.6 ms | 53 |
| wallpaper and the translucent rounded panel | 26 ms | 38 |
| four windows with shadows, tabs and bodies, the panel (82 quads, 9 draws) | 91 ms | 10.8 |
| eight windows (150 quads, 17 draws) | 146 ms | 6.7 |
| the four-window scene on the laptop's Intel GPU | 0.9 ms | 1,077 |
| a small triangle on the board (`turning -offscreen`) | 2.1 ms | 462 |

**The time is the pixels**: about 18 ms a million plain pixels and about 40 ms a million pixels of rounded or
soft-edged shading (a screen at 720p is 0.92 million, at 1080p 2.07). The CPU's part is small (2 ms to record
a draw's commands; the list itself 0.05 ms).

**So this GPU cannot repaint a screen each frame.** One plain layer at 720p is already over a frame at 60 Hz, and a
desktop is several layers deep. What follows for the design:

- Draw **what changed and nothing else**: a clip to the damage, the picture kept from the frame before.
- **What moves, moves on a plane.** The display controller scales, blends and converts as it scans, at no cost in
  time: the pointer and video are there already; a dragged window and the window in front belong there too.
- The shader's rounded path is for the pixels that need it (corners, edges, shadows), never for a window's body.
- Whether the GPU or a processor is the faster for a given area on this board is **measured, not assumed**: the
  processors copy plain pixels faster than this GPU shades them; the GPU's worth here is blur and blending done
  beside the processors, and programs that draw 3D.

## The same work on a processor (the software canvas, one U74 core, the same day)

| Operation | A processor | The GPU | Faster here |
|---|---|---|---|
| fill, opaque | 3.5 ms a million pixels | 18 | the processor, five times |
| copy a picture (a window's body, a wallpaper) | 5 to 6 | 18 or more | the processor, three times |
| fill, translucent | 16 | 18 | about the same |
| a picture with its alpha | 21 | 18 to 40 | about the same |
| a rounded rectangle | 4.3 | 40 | the processor |
| a window's shadow (blur 28) | 62 | 40 | the GPU, and beside the processors |
| blur (radius 12, two passes) | 238 | not measured yet | to be measured: the GPU's likeliest win |
| moving, scaling or blending a whole surface | a copy each frame | a draw each frame | **a display plane: no time at all** |

There are four processors and one GPU, and the GPU works beside them. So the accelerant's hooks, as BeOS's were,
are chosen by what the hardware is good at: **planes** for whatever moves or plays, **processors** for plain
pixels inside the damage, **the GPU** for shadows, blur and glass (made once and kept, not once a frame) and for
programs that draw 3D. One interface above them all: the draw list.

Not yet: text (a glyph atlas), pictures in the canvas's byte order without a copy at upload, a window's surface
as a texture without a copy, linear filtering, drawing only the damage, and the display server on it.
`tests/gpu/display/turning.c` still has its own copy of the display's set-up; it should use this one.
