# rio-recorder

Sound Recorder (plan E5.12; Matt, 2026-12-29: an "audio recording and playing app with spectrum analyzer ...
similar to original Windows 98 audio recorder but more modern", so that recording and playing can be tried by
hand). In the Menu under Multimedia.

```
rio-recorder [file.wav]
```

| In the window | |
|---|---|
| The menu bar | **File**: New (lets go of the sound that is there), Open... (a WAV file, chosen with Files' chooser), Save, Close. **Input**: the microphones that are plugged in, the chosen one marked; the next recording is taken from it. **Output**: the outputs there are (the jack, USB sound devices); choosing one is the sound server's own choice, as in System Settings, and it starts again. |
| The dark panel | The spectrum of the moment while recording or playing: 32 bars from 50 Hz to 16 kHz, each a like step in pitch, lights from sea green to rose over 72 dB, a white cap that sinks from where a bar last reached. |
| The clock and its line | Where it is and how long the sound is. |
| Record | Takes sound from the microphone named at the right until Stop (ten minutes at the longest). What was there before is let go. |
| Stop | Ends a recording or a playing. |
| Play | Sends what is there to the sound server, so it comes out of the output chosen in System Settings. |
| Save | A WAV file (16-bit) in `~/Music`, `recording-<date>-<time>.wav`. |
| The name beside the buttons | The microphone chosen: the one of System Settings (Sound, Input) when the program starts, or the Input menu's. |

A WAV file named when the program is started is opened for playing (16-bit, one or two channels).

**How it is made.** `src/wave.c` is the part with no device and no window, host-tested: the WAV header written
and read (hostile files included), the spectrum (a 1024-point transform under a Hann window, the loudest bin of
each band), the clock's text. Recording reads the kernel's microphone devices (`/dev/mic<n>`: `PCM_SETUP`, the
ring mapped, a read that waits for the next 10 ms period). Playing is a stream of the sound server's
(`userland/soundd/src/stream_client.h`). The spectrum is drawn away from the window and put into it in one pass.
The list of microphones and the choice are `userland/soundd/src/usbin.h` (`/proc/usbaudio`, `/etc/rio/sound-input`).

**Not yet:** no place can be chosen on the line to play from; no level control for the microphone; the window
does not resize; nothing but WAV is opened or saved.
