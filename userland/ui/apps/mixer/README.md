# rio-mixer

The Mixer (plan E5.5): the volumes of the outputs, the inputs and each playing program, as vertical faders in a
window of their own. System Settings (Sound, and its Volume view) sets the same volumes; the two follow each other.

```
rio-mixer
```

| In the window | |
|---|---|
| **Outputs** | One fader: the master volume, named after the output everything plays through (the jack, or the USB sound device chosen in System Settings). The sound server plays to one device at a time and has one volume for it, so there is no fader for each output; another output is chosen in System Settings or the Sound Recorder (the server starts again). |
| **Inputs** | The microphones that are plugged in, the chosen one in ink with a dot before it. **No fader and no mute**: nothing in the system sets a recording level (the kernel's `/dev/mic<n>` has none, and the sound server does not record). The input is chosen in System Settings (Sound, Input); the Mixer only shows it. |
| **Programs** | One fader for each program playing now, under its name ("Program <pid>" when it gave none). "Nothing is playing" when there is none. |
| A fader | Dragged with the mouse (a press anywhere on its track brings the knob there), or moved 5% a notch by the wheel anywhere over its column. Under it the level in percent and **Mute**. A change is stored at once and heard within one period of the sound server. |
| Mute | The sound server has no mute, so muting stores 0 and the Mixer keeps the level that was there; pressing again gives it back. A muted fader raised by hand, here or in System Settings, is not muted any more. The kept level is the running Mixer's: closed and opened again, a muted fader is one at 0%. |
| The menu bar | **File**: Close. **View**: Refresh (reads everything again now). |

The window reads everything again twice a second: programs appear and vanish, and a level set elsewhere moves its
fader. Without a sound server the groups say so, and the faders come when it starts.

**More programs than fit.** The window is 860 wide and not resizable; the Programs group holds eight faders (58
pixels each at the least; fewer stand farther apart, up to 96). The sound server has 16 slots: with more than eight
playing, the first eight by slot are shown and the title says "Programs (8 of 11 shown)". The others keep their
volume and can be set in System Settings.

## How it is made

- `src/fader.{h,c}` — pure, host-tested (`test/fader_test.c`): a level and where its knob stands, the pointer's row
  back to a level, the wheel's step, the mute's memory, faders laid out in a width (none, one, many, more than fit),
  a name cut to its room (overlong, control characters, never inside a UTF-8 character).
- `src/soundin.{h,c}` — the inputs there are and the chosen one, read from `/proc/usbaudio` and
  `/etc/rio/sound-input` through `userland/soundd/src/usbin.h`.
- `src/mixer_main.c` — the window.
- The volumes are System Settings' `mixer.{h,c}` (`userland/ui/apps/settings/src/`), compiled in as they are: words
  in the streams area `core.servers.audio.playback` (`userland/soundd/src/streams.h`) that soundd reads every period.
  The sound server gives no text to parse: a program's name is 16 bytes of the area, made showable there
  (`mixer_streams`, tested in Settings' `mixer_test`). The output's name comes from Settings' `soundapply_list`.
- For the host build the mixer depends on Settings' `:mixer` library (`//userland/ui/apps/settings:mixer`).

## Building

```
bazel test //userland/ui/apps/mixer/...     # the fader's tests; the program compiles for the host
sh userland/ui/apps/mixer/build_board.sh    # out/rio-mixer for the board
```

On the board it is `/usr/bin/rio-mixer`, and must be let into these areas (`userland/rootfs/etc/rio/areas.d/`):
`core.servers.audio.playback` (`10-audio.conf`) and, as every program with a window, `core.servers.display.windows`
and `core.servers.display.surface.0` to `.3` (`30-windows.conf`). It does not use the clipboard.

**Not yet:** the window cannot be resized; no input can be chosen here; no keyboard; no level meters (the area
holds no measured level).
