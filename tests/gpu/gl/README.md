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
