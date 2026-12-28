# OpenGL ES through Zink (plan E2.4)

`eglprobe.c` draws a triangle offscreen with OpenGL ES 3 and reads it back. It is built by
`tools/toolchain/build_userland_musl.sh` (stage `mesagl`, which builds Mesa's Zink, EGL and GLES libraries into
`.cache/b5/mesa-gl-stage`), not by Bazel: it needs that tree's headers and libraries.

On the board the libraries are in `/opt/rio/gl/lib` (not `/usr/lib`: GTK would find an EGL there):

```sh
export LD_LIBRARY_PATH=/opt/rio/gl/lib PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 \
       MESA_LOADER_DRIVER_OVERRIDE=zink EGL_PLATFORM=surfaceless
./eglprobe        # one frame: the driver's name, a checksum, three pixels; exit 0 when the picture is right
./eglprobe 100    # a hundred, timed, drawn and with the read-back
./eglprobe 60 1280 640   # at a window's size
```

The reference is `refs/minikern/2026-12-25-gl-through-zink.txt`.

## Straight into a buffer the display shows

`eglscanout.c` draws the same triangle into a dumb buffer of the display card (`/dev/dri/card1`), shared with the
GPU as a dma-buf (`EGL_EXT_image_dma_buf_import`) and bound as a framebuffer object's colour target. Nothing is
read back through GL: the picture is looked at in the card's own mapping.

```sh
./eglscanout               # one frame of 256 x 256: three pixels; exit 0 when the picture is right
./eglscanout 60 1280 640   # sixty, timed, at a window's size
```

It is the path a window drawn by the GPU takes (plan E2.3, E2.4): 8.6 ms a frame at 1280 x 640, where the
read-back made it 48.8 ms.

With rows-before and an area's name, the buffer is a part of that named area, as a window's picture is a part
of its program's surface (the kernel's `NAMEDAREA_IOC_GPU_PART`), and the time to make it fresh for the CPU and
copy it out is printed too:

```sh
echo "area test.gpu.picture size=16M rw=/usr/bin/eglscanout" > /dev/area-policy
eglscanout 60 1280 640 16 test.gpu.picture
```

## glinfo and gears: what glxinfo and glxgears are elsewhere (2026-12-26)

RIO has no X server and so no GLX: GL here is OpenGL ES through EGL with no window system. `glinfo [-b] [-c]`
(`-b` leaves the extension lists out, `-c` adds the table of EGL configurations, glxinfo's visuals: 36 here, all
for off-screen surfaces, as there is no window system to have a window configuration for)
(`/usr/bin/glinfo` on the board) tells what glxinfo tells, in its order (Matt, 2026-12-27: "glxinfo-like data:
displayd status, DRI status and instructions coverage by mesa"):

- **the display server**: displayd's process, whether it composes on the GPU or on a processor, the desktop's
  size and whether it serves Wayland clients (displayd says so in `/run/displayd.status`, written when it
  changes), and the display (`/proc/display`: output, mode, rate, monitor);
- **direct rendering**: Yes or No, the two DRM nodes, and the kernel's GPU driver (up, the core and its clock,
  resets since boot);
- who draws (vendor, renderer, version, shading language);
- **Mesa's coverage of OpenGL ES on this GPU**: each version whole or not, the shader stages, and for the
  version it stops short of, its parts one by one. Today: 2.0, 3.0 and 3.1 whole, vertex, fragment and compute
  shaders, 134 extensions, and 14 of the 21 extensions OpenGL ES 3.2 was made of (no geometry or tessellation
  shaders, no texture buffers or cube map arrays, no advanced blend equations);
- the limits and the extensions of EGL and of GL.
`gears [-size w h] [-seconds n] [-ppm file]` turns the three lit gears into a picture of its own and counts the
frames as glxgears does (`N frames in 5.0 seconds = F FPS`); `-ppm` saves the last picture. Both are built with
the GL stack (`tools/toolchain/build_userland_musl.sh`), and run with the environment at the top of this file.
`teapot` takes the same options and turns the Utah teapot (32 Bezier patches cut into 6,400 triangles; the
patches are freeglut's, `teapot_data.h`, its notice kept). `glbench.h` is what all of them share, `glscene.h`
what the two lit scenes share.

| Where | gears at 1280x720 | at 640x360 | teapot at 1280x720 | at 640x360 |
|---|---|---|---|---|
| the board: zink over PowerVR BXE-4-32 at 614 MHz, Mesa 26.3.2 with RIO's ten patches (2026-12-27) | **240.7 FPS** | | **228.8 FPS** | |
| the same with nine patches | 173.3 FPS | | 168.4 FPS | |
| the same with seven patches | 120.2 FPS | | 125.0 FPS | |
| the same with six patches | 95.5 FPS | | 96.7 FPS | |
| the same with the first four patches | 88.9 FPS | 136.7 FPS | 93.8 FPS | 127.2 FPS |
| the same with the core at 409.6 MHz (`minikern.pvrclk=3`) | 71.0 FPS | 122.2 FPS | 74.0 FPS | 106.4 FPS |
| the same with the patches' controls set (Mesa as released) | 35.9 FPS | 82.0 FPS | 37.1 FPS | 67.0 FPS |
| the laptop: Intel UHD 620 | 1,995 FPS | | 1,922 FPS | |

A frame ends with `glFinish` since 2026-12-26 (it read a pixel back before, which cost every frame a copy:
gears 32.6 and teapot 33.6 FPS that morning are with that, on Mesa as released; `GLBENCH_READBACK=1`). `-angle d` draws every frame at one angle, so that two runs' pictures can be compared to the byte. `-empty`
clears the picture and draws nothing: 155 FPS, which is what a frame costs the processor through zink before its
first triangle. Why the patches help and what is left: `docs/gpu/mesa-on-rio.md`.

### In a window on the desktop (2026-12-27)

`gears -window` and `teapot -window` (installed as `/usr/bin/rio-gears` and `/usr/bin/rio-teapot`, the names the
window areas' policy knows) turn in a window of RIO's desktop and count their frames the same way: what running
glxgears is elsewhere. `glwindow.h`: the window keeps two pictures in its connection's surface (displayd's
`REQ_SHOW`, through `userland/ui/firefox/src/rio_window.h`), the kernel gives each as a GPU buffer, GL draws the
one the desktop does not show and shows it when it is finished. The desktop, composing on the GPU, takes the
same memory as its picture of the window (both pictures stay imported: `surface_before` in displayd's `gpu.h`),
so no pixel of it passes a processor. The scene keeps 12 pixels of margin from the window's borders (Matt,
2026-12-27: every window has them): the pictures carry alpha, the margin is left clear and the window's glass
shows there. `-size w h` is the scene's size (640x400 without), `-seconds 0` runs until the window is closed.
The Menu's "Graphics" submenu starts both that way: they are linked with the GL libraries' place
(`/opt/rio/gl/lib`) and say what GL on RIO needs in the environment themselves when nobody has (`glbench_open`).

```sh
export LD_LIBRARY_PATH=/opt/rio/gl/lib PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 \
       MESA_LOADER_DRIVER_OVERRIDE=zink EGL_PLATFORM=surfaceless
rio-gears -window &
rio-teapot -window -size 420 300 &
```

On the board: gears alone in its 640x400 window 99.5 FPS with the desktop composing every picture of it (the
same scene offscreen: 150); gears and the teapot in two windows at once 75 to 85 FPS each. The desktop is late
with one frame in five meanwhile (440 of 2,182): the programs draw as fast as they can and share the one GPU
with it. There is no pacing to the display's rate yet.

**2026-12-28, thirteen patches, on the kernel whose cycle counter runs again** (it stood still for a day,
`kernel/CLAUDE.md`): `glinfo -b` as above (composing on the GPU, direct rendering, 614.4 MHz, 0 resets);
gears 238.6 and the teapot 226.7 FPS into their own pictures at 1280x720; in a window, one after the other,
205.6 and 192.3 FPS, the desktop at 60.0 frames a second meanwhile but late with 510 of 1,294 of them,
composing 15.4 ms a frame: the benchmark takes the GPU as fast as it can and there is still no pacing.

**In step with the desktop unless told otherwise** (2026-12-28, `glwindow_runs_free`): in a window the two
draw a picture for each of the desktop's frames, as glxgears keeps to the display's rate, and
**`vblank_mode=0`** in the environment (glxgears' own word) lets them draw as fast as the GPU can. In step:
gears 60.1 and the teapot 60.1 FPS, the desktop late with 61 of 1,296 frames. `vblank_mode=0`: 205.5 and
196.5 FPS, the desktop late with 450 of 1,293. Into their own pictures (no `-window`) they always run free.

Before a frame ends the depth buffer is said to be done with (`glInvalidateFramebuffer`, as a window's swap
says by itself; `GLBENCH_KEEP_DEPTH=1` leaves that out). It is worth 1% here: gears 96.0 against 95.0 FPS at
1280x720, teapot 98.5 against 97.0.

**Where an empty frame's time went, and patch 0007** (640x400, `-empty`). With six patches: 177 FPS, 5.6 ms
a frame, of which the GPU was busy for 1.0 ms (one geometry job of 0.18 ms and two fragment jobs of 0.42 ms,
`/proc/gpujobs`). The rest was the processor's: every frame the Vulkan driver made and destroyed the render
target's data (a free list, a render-target dataset and five buffers, each mapped and unmapped: 2.1 ms inside
the kernel alone, by `/proc/drmcalls` before and after), because it built the whole render state anew for each
`vkCmdBeginRendering`. Patch 0007 keeps render states (`docs/gpu/mesa-on-rio.md`): an empty frame 405 FPS
(2.5 ms), gears at this size 235 (it was 150), and the 1280x720 figures in the table above. RIO's renderer uses
a framebuffer object of Vulkan's older kind, which the driver always kept, and clears a 720p picture 586 times
a second: what is left between 405 and that is zink's own work a frame and the second fragment job.

**Where a frame's time went with eight patches (1280x720, `/proc/gpujobs`, 2026-12-27).** The GPU was the
limit, not the processor, which is what pointed at the shaders' length (patch 0009 then took 30 of the lit
shader's 64 instruction groups away: gears 173 FPS, teapot 168):

| a frame | in all | the GPU sorting geometry | the GPU painting | the rest (the processor: zink, the driver, the kernel) |
|---|---|---|---|---|
| gears, 120 FPS | 8.3 ms | 0.4 ms | 6.0 ms | 1.9 ms |
| teapot, 124 FPS | 8.1 ms | 1.7 ms | 5.9 ms | 0.5 ms |
| cleared and nothing drawn, 328 FPS | 3.1 ms | 0.2 ms | 1.1 ms | 1.7 ms |

With nine patches the same three, measured again:

| a frame | in all | the GPU sorting geometry | the GPU painting | the rest (the processor) |
|---|---|---|---|---|
| gears, 173 FPS | 5.8 ms | 0.4 ms | 3.6 ms | 1.9 ms |
| teapot, 169 FPS | 5.9 ms | 1.3 ms | 3.9 ms | 0.7 ms |
| cleared and nothing drawn, 328 FPS | 3.1 ms | 0.2 ms | 1.1 ms | 1.7 ms |

Clearing a 720p picture is 1.1 ms of the painting by itself, and the processor's 1.7 to 1.9 ms a frame is zink,
the driver and the kernel's requests: between them they are half of a gears frame now.

**With ten patches (the same day): the processor's part is gone.** It was the driver compiling two shader
programs for every render (Mesa patch 0010, `docs/gpu/mesa-on-rio.md`):

| a frame | in all | the GPU sorting geometry | the GPU painting | the rest (the processor) |
|---|---|---|---|---|
| gears, 241 FPS | 4.15 ms | 0.35 ms | 3.5 ms | 0.3 ms |
| teapot, 229 FPS | 4.36 ms | 1.33 ms | 2.6 ms | 0.4 ms |
| cleared and nothing drawn, 631 FPS | 1.58 ms | 0.19 ms | 1.1 ms | 0.3 ms |

A frame is the GPU's now: what is left to gain is in the painting (the shaders' length and the clear).

`/proc/gpujobs` counts two fragment jobs a frame. One is the picture; the other is the stand-by command for a
partial render that goes with every geometry job (as on Linux: Mesa hands in geometry, that command and the
fragment job together), which the firmware finishes with the geometry without painting. Its time is the
geometry's, and is taken off above. So nothing is painted twice. What is left to gain is in the painting: the
cost of a pixel follows the length of its compiled fragment shader (`docs/gpu/mesa-on-rio.md`, "Known cost left").

The board's pictures are the laptop's (`-ppm`). **A timing run saves its picture and somebody looks at it**:
on 2026-12-26 a firmware setting made "nine layers in 1.1 ms", and the pictures were one flat colour.

## A film frame from the video unit to a picture, through the GPU alone (2026-12-27)

**`nulltex`** (2026-12-27) draws with a sampler that has no texture bound, then with one, then with none
again: the unbound reads must be the same and the GPU must not fault. It is the check of Mesa patch 0013,
which takes the "is this texture null?" test out of every sample.

**In a window, read the display server's figures too** (2026-12-27): `kill -USR1 <displayd>` before and
after a run puts its frames a second, its late frames and its composing time in `/var/log/displayd.log`.
gears said 234 frames a second in a window while the screen got 27: the display server was copying the
window every frame (`userland/ui/accel/README.md`, the last section). With that mended: gears 221 and
the teapot 197 in a window, the display server at 60.0.

**`vpuframe` also asks `textureSize()` of the frame's planes** (2026-12-27), in the vertex and in the fragment
shader, with a program that draws the answer, and fails when it is not the frame's size: the driver answered
half for every imported buffer (`patches/mesa`, 0011), which nothing here noticed because these tests sample
with coordinates from 0 to 1 and a browser does not.

`vpuframe <raw H.264 file> [frame] [-ppm file] [-time n] [-size w h]` is the test of the kernel's
`VPU_IOC_FRAME_GPU` (`kernel/src/kernel/vpu_node.h`) and of `vpugl.h`, which rio-vlc uses: the unit
(`/dev/video-decoder`) decodes, the kernel gives the frame's memory as a GPU buffer, its luma is imported as an
R8 texture and its chroma as a GR88 one at its offset in the same buffer (Mesa patch 0008 makes that offset
count), and a fragment shader converts (BT.709, video range) into a picture. No pixel passes a processor.

| Big Buck Bunny 1080p30, on the board | |
|---|---|
| frames 300 and 1000 against a software decoder's (FFmpeg, same matrix), mean difference a channel of 255 | 2.6 and 2.8 |
| a frame decoded, converted to 960x540, finished and given back | 23.8 ms: 42.1 a second |
| the same converted to 1920x1080 | 53.6 ms: 18.7 a second |
| of that the GPU's fragment work, by `/proc/gpujobs` | about 10 ms at 960x540, 40 ms at 1920x1080 |

Two things it found:

- **The unit decodes what it has been given as whole pictures.** Fed 64 KiB at a time, it ran dry in the middle
  of pictures and decoded the halves: frame 250 was 23 levels from the software decoder's, frame 300 fifty, and
  the pictures looked washed over. The device now takes a write whole or not at all, and a program writes one
  picture (access unit) a call; `picture_end` here finds where one ends in a raw stream.
- **A frame's textures are made once.** Its memory is the same for the whole stream; importing every frame anew
  cost 62 ms a frame.

What is left: the shader's cost a pixel (about 20 ns, against 8 for a plain quad), and 1080p60 needs the display
plane (`rio-video -hw`), which converts in the display controller.

