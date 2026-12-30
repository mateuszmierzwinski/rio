# rio-vlc

VLC on RIO's desktop (plan E4.14, Matt 2026-12-27: "Now we're ready to port VLC"; E4.27: full screen, equalizer, picture adjustments, stop, loop, speeds, tracks): **VLC's own engine under a
window and controls of ours.** The engine is libvlc 3.0.24, built from VideoLAN's source for the board: its
readers, FFmpeg for containers and codecs, its clock, its sound through RIO's libpulse onto soundd. The window is
libui's, the bar under the picture is `src/controls.c`. No Qt, no interface of VLC's, no `vlc` program.

```
rio-vlc <file> [VLC's own options, as its command line takes them]
```

| Under the title bar | |
|---|---|
| Media | Open File... (Files' chooser; the film plays in the same window), Quit |
| Playback | Play / Pause, Stop, Loop (marked while on), Jump Backward and Forward (ten seconds), and the speeds 0.25x, 0.5x, 0.75x, 1x, 1.25x, 1.5x, 2x (the one in use marked) |
| Audio | Mute, Increase and Decrease Volume, Equalizer..., and under a line the film's audio tracks by VLC's own descriptions (the one in use marked; "Disable" is VLC's) |
| Video | Full Screen (marked while on), Adjust... |
| Subtitle | the film's subtitle tracks by VLC's descriptions, "Disable" among them; "No subtitle tracks" when the film has none |

VLC's own menu bar belongs to its Qt interface, which is not here; this one is ours (`userland/ui/libui/src/ui_menu.h`, the window library's, as Task Manager's and the Terminal's),
with the engine's doings a person asks for most under VLC's names. `ui_menu` has no lists inside lists, so the speeds and the
tracks are items of their menus. Started with no file (from the Menu, Multimedia),
rio-vlc asks for one with Files' chooser. Its icon in the Menu, the panel and the title bar is VLC's own, read from
`/usr/share/icons/hicolor/48x48/apps/vlc.png` (part of VLC's installed files; RIO's tree holds no artwork of VLC's or Firefox's).

| On the bar | |
|---|---|
| the line at the top | where the film is; press or drag to seek |
| the first round button | play and pause; a film that ended or was stopped begins again |
| the second (a square) | stop: the film ends, and the window shows the file's name as before a film |
| the third (a closed track) | loop: blue while the film begins again when it ends, grey while it does not |
| the clock | "0:33 / 10:34" |
| the line at the right | the volume |

| Keys and the mouse | |
|---|---|
| Space, a click on the picture | play and pause |
| a double click on the picture, `F` | full screen, and back |
| Escape | shuts an open panel; else leaves full screen; else closes the program |
| Left, Right | ten seconds back and forward |
| Up, Down | the volume |
| `q` | closes |

The picture keeps 12 pixels of the window's glass around it, as every window's content does. The window is never
narrower than 480 pixels of picture (504 in all): a film narrower than that stands in its middle.

## What the card E4.27 added, and how each is made

**Full screen** (a double click, `F`, Video > Full Screen; Escape leaves). The desktop is asked with
`rio_window_fullscreen`; it answers with a new size for the window (`RIO_RESIZE`, the event a maximized window
gets), which the renderer follows with `rio_window_resize` and new targets. So the window also follows the
title bar's maximize now, which it did not before. `src/layout.c` says where the parts stand: in full screen the
picture is the largest of the film's proportions that fits the whole window, in the middle, the rest black; the
menu bar is not drawn; the bar is drawn over the picture's last rows on a dark ground, for three seconds after
the pointer last moved (and while one of its lines is held). Leaving restores bar and menu when the desktop has
given the old size back. A film a processor decodes is decoded at 960x540 at most and stretched by the GPU; the
unit's frames are sampled at their own size.

*One click or two* (`src/clicks.c`): a press on the picture does nothing at once. If a second press comes within
400 ms and 6 pixels, the two are a double click and playback is never touched; if none comes, the main thread
plays or pauses when the 400 ms are over. A single click therefore acts 0.4 s after the press: that is the price
of a film that does not pause and start again on its way to full screen.

**Audio > Equalizer...** (`src/eq_panel.c`): a panel over the picture, 468x236, which fits the smallest window.
A switch (On/Off), a button that names the preset and opens the list of VLC's presets by VLC's names
(`libvlc_audio_equalizer_get_preset_count/_name`; their values are read once with `_new_from_preset`), and
upright sliders from +20 dB down to -20 dB: the preamp ("Pre") and VLC's ten bands under their frequencies
(`_get_band_count/_frequency`). A press on a slider and a drag from there to anywhere sets it. Taking a preset or
moving a slider turns the equalizer on. Every change is given to VLC by the main thread within a twentieth of a
second: a new `libvlc_equalizer_t` with the preamp and each band set, `libvlc_media_player_set_equalizer` (NULL
when off), and the equalizer let go, as VLC's header allows. VLC keeps the settings for the films that follow in
the same run. The close box or Escape shuts the panel.

**Video > Adjust...** (`src/adjust_panel.c`, `src/adjust.c`, `src/shaders.h`): brightness, contrast and
saturation, each from -100 to 100 with 0 for none, and Reset. VLC's adjust filter works on pictures in memory,
and a film the video unit decodes never is one, so the adjustment is made where the picture is drawn. The player
has its own programs: `film_yuv_fragment_text` (the conversion of `tests/gpu/gl/vpugl.h`, word for word, then
`adjusted()`) for the unit's frames and `film_rgba_fragment_text` for a processor's pictures, so the sliders work
whichever decoder is in use; the sheet has a third, unadjusted. The uniform `adjust` is (brightness -0.5..0.5,
contrast 0..2, saturation 0..3): contrast about middle grey, brightness added, saturation about the colour's
BT.709 grey, the result kept within 0 and 1. `adjust.c` holds the mapping from the sliders and the same sum in
C, which the host tests check (neutral values change nothing, the ends, clamping). The shaders pass
`glslangValidator` on the host; whether the board's driver takes them was not seen here.

**Stop, loop, speed, tracks.** Stop is `libvlc_media_player_stop`; the renderer is then told to show no picture.
Loop: the main thread, which asks VLC its state every twentieth of a second, starts a film again when the state
is "ended" and Loop is on. The speeds are `libvlc_media_player_set_rate` with `src/speed.c`'s rates. The tracks
are read (`libvlc_audio_get_track_description`, `libvlc_video_get_spu_description`, and which is in use) when VLC
says a track came, went or was chosen (`MediaPlayerESAdded`, `ESDeleted`, `ESSelected`, and `Playing`): VLC's
callback only raises a flag and the main thread asks, so nothing of VLC's is called from inside one of its
callbacks. At most twelve tracks of each kind are listed.

**Who does what.** Menus, keys and the bar's buttons all ask by number; the event thread puts the number in a
short queue and the main thread runs what it means from one table (`doings` in `src/vlc_main.c`): everything
that is VLC's to do happens on the main thread. Only the seek line still tells VLC from the event thread, as before.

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
  chroma as two textures; NV12 to RGB in `src/shaders.h`'s shader) into the window's picture: **no pixel of the film passes a
  processor**. A film FFmpeg decodes arrives as memory and is uploaded as a texture. The bar, the menus, the
  panels and the file's name are drawn by canvas into a sheet the size of the window's content, uploaded when
  they change, and laid over the picture (not at all while it is empty, as in full screen with the bar away).
- **`src/controls.c`** is the bar: where things are, what a place means, how a film fits a window, the clock's
  text, the bar's picture. With it, all pure and tested on the host (`bazel test //userland/ui/apps/vlc/...`):
  `layout.c` (where the parts stand), `clicks.c` (one click or two), `slider.c` and `panel.c` (what the panels
  are made of), `eq_panel.c`, `adjust_panel.c`, `adjust.c` (the colours' arithmetic), `speed.c`, `tracks.c`.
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
- A playlist. (Resizing by the window's edges: the player follows any size the desktop asks for now, but that was not tried.)
- **Subtitles are chosen, not yet seen.** The stage's VLC has no text renderer but the dummy one
  (`lib/vlc/plugins/text_renderer/` holds only `libtdummy_plugin.so`: no FreeType), so a text subtitle track that
  is chosen in the Subtitle menu is decoded and not drawn. And a film the video unit decodes reaches VLC as 16x16
  stand-ins: whatever VLC would draw over a picture has nowhere to go there. Showing subtitles needs FreeType in
  `tools/toolchain/build_media_musl.sh`, and for the unit's films a way of ours to draw VLC's subtitle regions.
- **Not verifiable where E4.27 was written** (no board, no screen): everything of it that is seen or heard. The
  host tests cover the arithmetic, the places and the pointer's doings; `build_board.sh` compiles the player
  against the staged libvlc with `-Werror`; the shaders pass `glslangValidator`. To be shown on the board: full
  screen and back, the equalizer heard, the adjustments seen on a film of the unit, stop, loop, the speeds, the
  tracks. Not known until then: whether a speed set in one film stays for the next opened in the same run, and
  whether the desktop's full screen covers the window's own tab.
- The first full screen of a 1080p desktop may be refused: a window keeps two pictures, and a resize takes the new
  ones before it lets the old go (32 MiB for a connection). The window then stays as it is and says so on stderr;
  `F` again puts the menus back. At the board's 720p there is room.
- After a seek VLC calls some pictures late while it catches up (90 in the first seconds).
