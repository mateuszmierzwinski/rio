# motion

The games' motion kit (plan E5.23): a player's moves from the camera's pictures, written once and compiled into each
game that uses it. Not a program. Matt, 2026-12-30: "driven by camera so that kids can move ... We can use camera in
many games actually to make it fun for kids and move them."

| File | What it holds |
|---|---|
| `src/motion.{h,c}` | **The pure half.** Pictures of 160 by 120 luma samples in, with their times; out come the player's moves (`struct motion_moves`) and a one-bit outline of the player. No camera, no file, no clock, no allocation; integer loops over 19,200 samples. |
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
| `moves.room_known` | The kit has watched the room. Before that nobody is seen. |
| `moves.present` | Somebody is in the picture. |
| `moves.ready` | The kit knows where the player rests: the moves below mean something. |
| `moves.lean` | -1 to 1: where the body's middle is against where it rests, in body widths. **Mirrored**: negative is the player's own left, and left on the screen. 0 inside a dead zone, so a child who stands, stands. A step to the side is a full lean. |
| `moves.jumps` | A count: the game acts when it goes up. A jump is the body's top going up quickly; arms thrown up count, since small children jump that way. |
| `moves.spring` | How big the last jump was, 0 to 1: higher, livelier, or from a crouch just before. |
| `moves.crouch` | The body's top is well under where it rests. |
| `moves.lively` | How much of the body is moving, 0 to 1. |
| `outline` | 160 by 120 bits, as a mirror shows the player (`motion_outline_at`): for the game to show, so that the player sees what the game sees. |
| `pictures_a_second`, `cost_us` | The camera's rate, and the kit's mean time for one picture (reduce and judge) in the last second: what a game prints as its figures. |

## How it sees

It first **watches the room** until nothing has moved in it for a second and a half, and keeps that picture as the room
with nobody in it; a room that is never quiet is taken as it is after eight seconds. So a game asks the player to step
out of the picture for a moment. From then on a sample far from the room is the player's. There are no settings: how
far "far" is, and how much change counts as moving, follow the camera's own noise.

- **Light.** The room follows the picture wherever nobody stands, and a change of the whole picture's brightness (the
  camera's exposure when a white shirt steps in) is taken off before samples are judged.
- **What does not change becomes the room**: after three seconds when nothing moves near it either (a chair that was
  moved; a player who stands like a statue, who is back with the first move), after twenty-five seconds even beside a
  moving player (the place somebody stood while the room was watched).
- **A scene that changes whole** (the camera turned, the light switched) is watched anew.
- **The body** is the fullest column of the outline and what stands within a body's width of it. A thing moving far to
  one side is not the player, and a small thing alone is nobody.
- **Where the body rests** is where the player first stands still for a second (after seven seconds wherever they
  are), and follows slowly after: a player who stepped aside rests there in some twenty seconds.

## Nothing from the camera is kept or sent

A picture is read into one buffer, reduced, judged and overwritten by the next. It is never written to a file, sent or
logged; the buffers are cleared when the camera goes and when the reader stops. What leaves the kit is the moves and
the one-bit outline. The tests' pictures are made in code (`test/stage.{h,c}`: a room, the camera's noise, a bright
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
