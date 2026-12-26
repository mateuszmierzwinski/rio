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
