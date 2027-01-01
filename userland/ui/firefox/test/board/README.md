# Firefox on the board, measured

Two checks that need no eye on the screen (2027-01-01, plans E4.16 and E4.28). Copy `page/` to the board as
`/tmp/simplepage/` and the two scripts to `/tmp`, and run them there as root. They use profiles of their own
under `/tmp` and never the user's.

| Check | Run | What it says |
|---|---|---|
| A page with nothing in it | `sh /tmp/launch_timing.sh /tmp/ffprof-simple file:///tmp/simplepage/harness.html 1` (last word: 1 GPU drawing, 0 software) | `epoch0_ns`/`epoch1_ns`: the launch and the exit; `HARNESS origin_epoch_ms`: when the first navigation began; `HARNESS loads_ms`: ten loads of `index.html` in a frame, each from the request to two animation frames after its load; `stat0`/`stat1`: the processors' time before and after (`/proc/stat`) |
| A film | `sh /tmp/film_timing.sh 1 45` (the second number: seconds of playing let pass before the minute is counted; without it the figures are the browser's start, and vary by a factor of four) | `vpu_frames_given`: frames the video unit handed out; `FILM rows`: each second `[ms since it began to play, the film's clock in ms, frames in all, frames dropped]` for a minute |

The first run with a new profile is the profile being made: throw it away. The film is the 1080p30 Big Buck
Bunny in `/root/video-test/` (not in this repository).

What they said on 2027-01-01 is in `docs/ui/firefox-port.md` ("Where the time goes on a page with nothing in
it", "A film, counted").
