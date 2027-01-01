# rio-leafleap — Leafleap

RIO's own climbing game for children who move (plan E5.23; Matt, 2026-12-30: a game of jumping to the sky "driven by
camera so that kids can move"). Kip, a small quokka, hops up a giant beanstalk from leaf to leaf: out of the meadow,
past the treetops, through the rain, above the clouds and into the night. The player stands in front of the camera
and is the controller: lean or step to a side and Kip runs that way, jump and Kip hops.

```
rio-leafleap [-figures] [-nocamera] [-auto] [-seed N]
```

| Flag | |
|---|---|
| `-figures` | (or `LEAFLEAP_FIGURES` in the environment) says on stderr, once a second: frames a second, the time a frame's drawing took (the mean and the slowest), the camera's pictures a second and the motion kit's time for one. For measuring on the board. |
| `-nocamera` | The keys alone. The camera is never opened. |
| `-auto` | The game plays itself (`src/pilot.h`), climb after climb: a soak test, or something to watch. |
| `-seed N` | The same beanstalks each time: climb one grows from N, the next from N + 1. |

## How it is played

| | With the camera | With the keys (they always work) |
|---|---|---|
| Run | Lean or step left or right. A step is full speed; the smallest lean the kit reports is a third of it. | Left and Right, or A and D |
| Hop | Jump (throwing the arms up counts) | Space, Up, W or Return |
| A big hop | Jump high, be lively, or crouch first | Down (or S), then Space |
| Crouch | Crouch | Down or S |
| | | P pauses, N is a new climb, Escape pauses |

**There is no start to wait through** (Matt, 2026-12-31: the first kit held positions too long). The motion kit keeps
no picture of the room and asks nobody to step aside or to stand still: whoever moves in front of the camera steers
within a third of a second. While it sees nobody the plate at the top says "Wave! Kip goes where you go: step left,
step right, jump. Or play with the keys." Kip runs to the side of the picture the player stands on, the further from
the middle the faster, and a step is read while it is made. The keys play from the first frame.

**The player sees what the game sees.** The lower left corner shows the player's own outline as the kit has it (a
mirror), in an amber frame and whole while they find their place, in a green frame and smaller once the kit steers.
Over the outline a dart stands on every square that moved in the last second, pointing where it went. Under it four
signs light up with what the game reads just now: left, jump, crouch, right.

**No camera, a camera the WebCam program holds, or one pulled out in the middle of a climb** is said in the same
plate with the keys that play, and the game goes on; a camera plugged in or let go later is found within a second,
and the start's three steps come again.

**Nothing from the camera is kept or sent.** The game is given the player's moves and a one-bit outline by the kit
(`../motion/README.md`), shows the outline, and keeps neither. The one file the game writes is the highest leaf
reached, `$HOME/.config/rio/games/leafleap.score`.

## The rules (`src/leafleap.h` says them too)

- Kip goes up through a leaf and lands on it coming down. The leaves are numbered from the meadow; the highest one
  Kip stood on is the climb's height ("Leaf 37"), and the best is kept.
- The beanstalk has no end. Higher up the leaves are smaller and further apart, up to leaf 120. From leaf 8 some are
  **flower buds** that toss Kip three leaves up; from leaf 12 some are **pale leaves that sway** and carry Kip along;
  from leaf 30 some are **dry leaves** that droop and drop a moment after Kip lands.
- The view follows Kip up and never comes down. From leaf 20 an **evening mist** rises from below by itself, faster
  the higher the climb. Below leaf 20 nothing presses.
- **Losing is gentle.** A climb is over when Kip falls out of the view: Kip floats back to the meadow under a seed's
  parachute, the card says the leaf reached, and the next jump (or Space) begins the next climb, a second later.
- **Kind to small children:** a jump asked up to seven steps before Kip can make it is made on landing (the camera is
  a moment behind the child); one asked just after stepping off a leaf is still made; a leaf holds Kip ten pixels
  beyond its edge.
- **The sky changes with the height**, each stage turning out of the one below: The Meadow, The Treetops, The Rain
  Clouds, Above the Clouds, The Evening Star, The Night Garden (which has no end).

## How it is made

| File | |
|---|---|
| `src/leafleap.{h,c}` | The rules: the beanstalk a seed grows, a step of the climb, its end. Pure. |
| `src/pilot.{h,c}` | A player made of rules, for `-auto` and the tests. Pure. |
| `src/steer.{h,c}` | The keys and the kit's moves made into what a step is asked; the words about the camera. Pure. |
| `src/weather.{h,c}`, `src/figures.{h,c}` | The sky's stages and colours by height; the second's figures. Pure. |
| `src/painting.{h,c}`, `sky.c`, `stalk.c`, `kip.c`, `panel.c`, `cards.{h,c}` | The picture: everything is the canvas's shapes drawn in code (rounded rectangles, triangles, words), and the outline scaled in; no image files. Into any canvas: the window's, or one in memory. |
| `src/leafleap_main.c` | The window (libui: menu bar, "How to play"), the loop of events with thirty steps a second by the clock, the flags. It looks at the kit's reader each pass and never waits for the camera. |

```
bazel test //userland/ui/apps/games/leafleap/...
bazel run //userland/ui/apps/games/leafleap:render_frames -- <directory>   # the pictures as PNG files, no window, no camera
./build_board.sh                                                           # out/rio-leafleap, for the board
```

`render_frames` writes the start in each of its steps, the start with no camera in each of its four wordings, a
climb in each stage of the sky, every kind of leaf with Kip standing, crouching, rising and falling, a pause, and a
climb's end; and prints what a frame costs to draw on the host. The outline in its pictures is of a player made in
code.

## Measured, and not tried

**On the build host (2026-12-30):** a whole frame (the field, the outline's panel, the cards) is drawn in about
1.1 ms in every stage (`render_frames`: 1.00 to 1.15); the kit spends about 0.3 ms on a camera picture
(`../motion/README.md`). The pilot climbs 24 beanstalks in `pilot_test` with the rules' promises checked at every
step: to leaf 69 in the mean, between leaf 10 and leaf 189, at a little over a leaf a second.

**Not tried by me, and it must be before the card is done:**

- **On the board (2026-12-30), playing by itself (`-auto -figures`):** 29 to 30 frames a second, 10.3 ms a frame
  drawn without the camera; with the board's Logitech C922 on, still 29 to 30 frames a second, 15.2 ms a frame drawn
  (17.5 at most), the camera's 30 pictures a second each costing the kit 2.5 ms. The window opens, the menu draws,
  and the reader's thread and the window get on. Nobody stood in front of the camera, and no picture of the window
  was taken while it was on.
- **Never tried with a real camera, and never by a child.** The motion kit has only seen pictures made in code. How
  far a child must lean, whether a small child's jump is read, whether the start's three steps are understood by
  somebody who cannot read them, are all open.
- No window was ever opened on the host either (it has no display server): the loop of events, the menu and the keys
  are written after Risky Birds' and compiled, and the pictures are `render_frames`'.

**Not done:** no sound (another card's); nothing to collect on the way up; the window does not resize; one player.
It is in the Menu under Games, in the window areas' policy and in the install list.
