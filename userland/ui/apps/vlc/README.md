# rio-vlc

VLC on RIO's desktop (plan E4.14, Matt 2026-12-27: "Now we're ready to port VLC"): **VLC's own engine under a
window and controls of ours.** The engine is libvlc 3.0.24, built from VideoLAN's source for the board: its
readers, FFmpeg for containers and codecs, its clock, its sound through RIO's libpulse onto soundd. The window is
libui's, the bar under the picture is `src/controls.c`. No Qt, no interface of VLC's, no `vlc` program.

```
rio-vlc <file> [VLC's own options, as its command line takes them]
```

| Under the title bar | |
|---|---|
| Media | Open File... (Files' chooser; the film plays in the same window), Quit |
| Playback | Play / Pause, Jump Backward and Forward (ten seconds), Half, Normal and Double Speed |
| Audio | Mute, Increase and Decrease Volume |

VLC's own menu bar belongs to its Qt interface, which is not here; this one is ours (`userland/ui/libui/src/ui_menu.h`, the window library's, as Task Manager's and the Terminal's),
with the engine's doings a person asks for most under VLC's names. Started with no file (from the Menu, Multimedia),
rio-vlc asks for one with Files' chooser. Its icon in the Menu, the panel and the title bar is VLC's own, read from
`/usr/share/icons/hicolor/48x48/apps/vlc.png` (part of VLC's installed files; RIO's tree holds no artwork of VLC's or Firefox's).

| On the bar | |
|---|---|
| the line at the top | where the film is; press or drag to seek |
| the round button | play and pause (a press on the picture does the same); a film that ended begins again |
| the clock | "0:33 / 10:34" |
| the line at the right | the volume |

Keys: Space plays and pauses, Left and Right move ten seconds, Up and Down change the volume, Escape or `q`
closes. The picture keeps 12 pixels of the window's glass around it, as every window's content does.

## How it is made

- **VLC itself**: stage `vlc` of `tools/toolchain/build_media_musl.sh` (pinned by sha256; VideoLAN's signature
  checked when the pin was taken) into `.cache/b5/vlc-stage`. Only what RIO needs is switched on: 227 plugins,
  6.6 MB stripped. libvlc and libvlccore are LGPL-2.1-or-later and are used through their public interfaces;
  nothing of VLC is in this repository.
- **`plugin/rio_vpu.c`** is a VLC "video decoder" module of ours (MIT): H.264 on the JH7110's video unit. VLC
  gives it a picture at a time; it writes each to `/dev/video-decoder` as Annex B in one call, and for each
  frame the unit puts out it queues a 16x16 stand-in picture that names the frame (`src/vpu_token.h`). VLC keeps
  time, order and sound around the stand-ins as around any pictures. Its priority is above FFmpeg's: without
  the unit, or for anything but H.264, VLC falls back to FFmpeg by itself.
- **`src/vlc_main.c`** is the player. One thread, the renderer, owns a GL context and the window's pictures
  (a window the GPU draws: `rio_window`, displayd's `REQ_SHOW`). When VLC says a stand-in is due, the renderer
  samples the unit's frame where it lies (`tests/gpu/gl/vpugl.h`: the kernel's `VPU_IOC_FRAME_GPU`, luma and
  chroma as two textures, NV12 to RGB in a shader) into the window's picture: **no pixel of the film passes a
  processor**. A film FFmpeg decodes arrives as memory and is uploaded as a texture. The bar and the file's
  name are drawn by canvas into a sheet the size of the window's content, uploaded when they change, and laid
  over the picture.
- **`src/controls.c`** is the bar: where things are, what a place means, how a film fits a window, the clock's
  text, the bar's picture. Pure; `bazel test //userland/ui/apps/vlc/...`.
- `sh build_board.sh` builds `out/rio-vlc` and `out/librio_vpu_plugin.so`.

## On the board

- `/usr/bin/rio-vlc`; `/usr/lib/libvlc.so.5`, `/usr/lib/libvlccore.so.9`, `/usr/lib/vlc/libvlc_pulse.so.0`
  and `/usr/lib/vlc/plugins/` from the stage, with `librio_vpu_plugin.so` in `plugins/codec/`; FFmpeg 9.1 and
  libpulse are the ones mpv uses, in `/usr/lib`; EGL and GLES in `/opt/rio/gl/lib`.
- The areas policy admits it to the window and sound areas; after swapping the binary,
  `areactl -dir /etc/rio/areas.d`.

## Measured (2026-12-27, Big Buck Bunny 1080p30, H.264 with MP3 sound, shown at 960x540)

| | a processor decodes (FFmpeg) | the video unit decodes |
|---|---|---|
| frames a second | under 30: VLC drops what comes late (385 in 40 s) | 30.0 (150 frames every 5.0 s) |
| pictures VLC calls too late, in 30 s | hundreds | 6 |
| the four processors | 90% busy | 68% idle |
| a frame inside the decoder | all four processors' time | 8 ms in the unit |

It plays with sound, pauses, and seeks (to 6:10: the picture is right and runs on). The film's MP3 track as a
file of its own plays in the small window a song gets.

## What it took, in the order it was found

1. **RIO's libpulse** lacked five calls and six names VLC uses, and answered `pa_stream_get_timing_info` from
   its last periodic refresh: the latency VLC reckons from it fell without end, and VLC padded with silence,
   flushed and dropped pictures as "5 seconds late". Current at every ask now.
2. **A processor is too slow for 1080p here**, and VLC's "hurry up" then skips pictures the next ones are built
   from. The software path keeps `--avcodec-skiploopfilter=4 --no-avcodec-hurry-up`: fewer pictures, whole.
3. **The unit's frames were not reachable**: they went to a display plane only. `VPU_IOC_FRAME_GPU` gives a
   frame as a GPU buffer. Mesa's PowerVR driver ignored an imported plane's offset (patch 0008), which the
   chroma plane needs.
4. **The unit decodes what it has as whole pictures**: a write is a whole picture now, taken whole or not at
   all (`kernel/CLAUDE.md`).
5. **VLC lets pictures go without a word** (before a seek's target; late). The module hears it through the
   picture's context, and a frame goes back to the unit when VLC drops its stand-in unshown. A frame the player
   has claimed for the screen stays out until the next one is due.
6. **The unit has few frames to spare** (two beyond what the stream needs, eight in all): the module gives it a
   picture only while fewer than three frames are out. Without that it ran dry after 19 frames, all of them in
   VLC's queue, and then refused every command. And asked "another frame?" when it has nothing to decode, the
   unit answers only after 40 ms: the module asks once for each picture it gave.

## Not there yet

- 1080p60 in a window: converting a frame on the GPU takes about 10 ms at 960x540 and 40 ms at 1920x1080, and
  the desktop composes on the same GPU. `rio-video -hw` shows 1080p60 on the display's own plane.
- H.265 (the unit has it; the kernel's driver does not yet), a stream whose size changes.
- Opening a file from inside the program, or from Files; a place in the Menu (it needs a file to start).
- Resizing the window, full screen, subtitles, a playlist.
- After a seek VLC calls some pictures late while it catches up (90 in the first seconds).
