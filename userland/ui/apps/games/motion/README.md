# motion

The games' motion kit (plan E5.23): a player's moves from the camera's pictures, written once and compiled into each
game that uses it. Not a program. Matt, 2026-12-30: "driven by camera so that kids can move ... We can use camera in
many games actually to make it fun for kids and move them."

| File | What it holds |
|---|---|
| `src/motion.{h,c}` | **The pure half.** Pictures of 160 by 120 luma samples in, with their times; out come the player's moves (`struct motion_moves`), a one-bit outline of what moved and the vectors it moved by. No camera, no file, no clock, no allocation; integer loops over 19,200 samples. |
| `src/motion_luma.{h,c}` | A camera's uncompressed (YUYV) picture reduced to those 160 by 120 samples (the luma only, the mean of each block, nothing decoded), and which of a camera's sizes to ask for: the smallest uncompressed one that comes 25 times a second or more (640 by 480 on the board's Logitech C922). Pure. |
| `src/motion_camera.{h,c}` | **The camera reader.** One thread of its own opens the camera, reads, reduces, feeds the pure half and keeps the latest moves and outline; a game calls `motion_camera_look` each frame and never waits for the camera. |
| `src/motion_camera_board.c` | The board's camera for the reader: `/dev/video0` by the kernel's own interface (`kernel/src/kernel/usbvideo.h`). A test gives the reader a camera made in code instead. |

## What a game gets

```c
struct motion_camera *camera = motion_camera_start(motion_camera_board()); /* NULL: play without */
struct motion_camera_view view;
motion_camera_look(camera, &view);   /* every frame; never waits */
motion_camera_stop(camera);          /* at the end */
```

| In `view` | |
|---|---|
| `state` | `MOTION_CAMERA_ON`, or why not: `_OFF` (no reader), `_NONE` (no camera, or pulled out), `_BUSY` (another program holds it: the kernel gives the camera to one program at a time), `_UNFIT` (no uncompressed size). `motion_camera_words(state)` says each in a few words. The reader looks again twice a second, so a camera plugged in or let go later is found. |
| `moves.room_known` | The kit has a picture before this one to compare with (from the second picture on). |
| `moves.present` | Somebody moved in the picture within the last second. |
| `moves.ready` | They have been seen for a third of a second: the moves below mean something. |
| `moves.lean` | -1 to 1: where the body's middle is against the picture's middle (a quarter of the picture's width is a full lean), pushed on by how fast it moves sideways, so a step is read while it is made. **Mirrored**: negative is the player's own left, and left on the screen. 0 inside a dead zone, so a child who stands in the middle, stands. |
| `moves.jumps` | A count: the game acts when it goes up. A jump is the body's vectors going up quickly; arms thrown up count, since small children jump that way. |
| `moves.spring` | How big the last jump was, 0 to 1: quicker, or from a crouch just before. |
| `moves.crouch` | The body went down and has not come up (believed for three seconds at the most). |
| `moves.lively` | How much of the body is moving, 0 to 1. |
| `outline` | 160 by 120 bits, as a mirror shows the player (`motion_outline_at`): every sample that changed in the last second. |
| `vectors` | 20 by 15 of them, one a square of 8 samples: where that square moved in the last second, as a mirror shows it. A game draws them over the outline. |
| `pictures_a_second`, `cost_us` | The camera's rate, and the kit's mean time for one picture (reduce and judge) in the last second: what a game prints as its figures. |

## How it sees

Matt, 2026-12-31, after trying the first kit (which kept a picture of the empty room and learned where the player
rested): "the position is hold too long. This makes moving vectors hard to calculate. I would assume this needs like
1 s max frame comparision to draw those vectrors". So the kit **keeps no picture of the room and learns no place of
rest**. Each picture is compared with the one before it, and nothing it knows is older than a second. The way is the
one of his `motrack` experiment (block matching for motion vectors), without its camera-motion step: this camera stands.

- **What changed.** A sample that differs from the picture before by more than the camera's own noise is warm for a
  second, and then forgotten. Noise is told from movement by the square: one sample here and one there is noise.
- **Vectors.** Each square of 8 by 8 samples in which something changed is looked for in the picture before, 6 samples
  to either side and 8 up and down; the shift that fits best is its vector, and none when no shift fits clearly better
  than its not having moved.
- **Light.** The middle one of all the samples' changes is taken off first, so the camera's exposure (a white shirt
  steps in) moves nothing; a picture that changed nearly whole (a light switched) is taken as one in which nothing moved.
- **The body** is the run of columns that moved in the last half second which the player was last seen in, or else the
  one with the most in it; a thing moving far to one side is not the player, and a small thing is nobody. Its box is
  what moved in this very picture when enough did.
- **Nobody is asked to step aside or to stand still.** Somebody who stands quite still is gone after a second and back
  with the first move.

## Nothing from the camera is kept or sent

A picture is read into one buffer, reduced, judged and overwritten by the next. It is never written to a file, sent or
logged; the buffers are cleared when the camera goes and when the reader stops. What leaves the kit is the moves, the
one-bit outline and the vectors. The tests' pictures are made in code (`test/stage.{h,c}`: a room, the camera's noise, a bright
player); none ever came from a camera.

## Tests and figures

```
bazel test //userland/ui/apps/games/motion/...
bazel run //userland/ui/apps/games/motion:motion_bench   # what a picture costs here
./build_board.sh                                         # out/motion-bench: the same for the board, no camera needed
```

| Test | What it covers |
|---|---|
| `motion_test` | A player who walks in, stands, leans (mirrored, growing with the way), steps, jumps (one jump; higher and from a crouch spring more; a slow stretch is none), crouches, dances, leaves, stands like a statue; a light coming up slowly; a chair moved and left; a thing moving far to one side; a small thing alone; a noisy camera; a room never quiet; a player who was in the room while it was watched; a scene changed whole; and what is no picture (no kit, no picture, wrong sizes, a time going backwards) refused with nothing changed. |
| `motion_luma_test` | The size chosen from what a camera offers, pictures reduced by their blocks' means, what cannot be reduced refused with nothing written. |
| `motion_camera_test` | The reader on a camera made in code: no camera, in use, no uncompressed size, pictures becoming moves, pulled out and found again, a camera fallen silent; a look never waits (the longest of 300 was under 20 ms while every read blocked), and a stop is prompt. |

**Measured on the build host** (2026-12-30, `motion_bench`, 600 pictures of 640 by 480): 138 microseconds a picture
reduced to luma and 173 judged for moves, about 0.3 ms together: under 1% of one of its processors at 30 pictures a
second.

**On the board (2026-12-30):** `out/motion-bench`, 600 pictures of 640 x 480 made in code: 1.34 ms a picture reduced
to luma and 1.71 ms judged for moves, 3.0 ms in all (about 9% of one processor at 30 pictures a second); inside the
game with the board's camera on, 2.5 ms a picture at 30 pictures a second. **It has never seen a real person**, a child least of
all: every number in `src/motion.c` (how far is far, how much of a body's width is a full lean, how high is a jump)
was set against pictures made in code and will want another look after the first trial. Known to be weak: a player's
shadow on a wall is taken for the player; somebody who stands still in the picture while the room is watched is in
the room, and their leans are read at half strength until they have been off that place; a second person in the
picture is not told from the first; a player in clothes of the wall's own brightness shows poorly; a crouch right
after standing still for seconds may be missed.
