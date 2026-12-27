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

RIO has no X server and so no GLX: GL here is OpenGL ES through EGL with no window system. `glinfo [-b]` prints
who draws (vendor, renderer, version, shading language), the limits and the extensions of EGL and of GL.
`gears [-size w h] [-seconds n] [-ppm file]` turns the three lit gears into a picture of its own and counts the
frames as glxgears does (`N frames in 5.0 seconds = F FPS`); `-ppm` saves the last picture. Both are built with
the GL stack (`tools/toolchain/build_userland_musl.sh`), and run with the environment at the top of this file.
`teapot` takes the same options and turns the Utah teapot (32 Bezier patches cut into 6,400 triangles; the
patches are freeglut's, `teapot_data.h`, its notice kept). `glbench.h` is what all of them share, `glscene.h`
what the two lit scenes share.

| Where | gears at 1280x720 | at 640x360 | teapot at 1280x720 | at 640x360 |
|---|---|---|---|---|
| the board: zink over PowerVR BXE-4-32, Mesa 26.3.2 | 32.6 FPS | 66.2 FPS | 33.6 FPS | 56.2 FPS |
| the laptop: Intel UHD 620 | 1,871 FPS | | 2,183 FPS | |

Four times the triangles cost the board nothing at 720p (the teapot is as fast as the gears): its time goes
into the pixels and into a fixed cost a frame, not into geometry.

The board's pictures are the laptop's (`-ppm`). **A timing run saves its picture and somebody looks at it**:
on 2026-12-26 a firmware setting made "nine layers in 1.1 ms", and the pictures were one flat colour.
