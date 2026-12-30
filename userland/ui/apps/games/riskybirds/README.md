# rio-riskybirds

Risky Birds (plan E5.9): RIO's own arcade game, on the native toolkit. A flock crosses the water at dusk, seen
from the side, and the player decides how much to risk.

```
rio-riskybirds
```

## The game, as implemented

- **You steer the lead bird** (the coloured one) up and down. Left alone it sinks slowly. It cannot fly above
  the top of the window.
- **The flock flies your path a moment later**, in a ragged line behind you: each follower is where you were
  five steps before the bird in front of it, a little above or below the path in turn. A new flight starts
  with two followers; a flock has eight at most.
- **Things come from the right.** Swells are low when they appear and go on rising, each at its own rate, to a
  height you cannot see beforehand. Reeds stand still in the water. Bands of wind (their marks point the way
  they push) press the leader down or lift it; steering is always stronger than the wind. Stray birds fly
  low: pass within a bird's length and they join the flock.
- **A follower that touches a swell or a reed is lost**; the ones behind close up. **The flight is over when
  the leader touches one, or the water.** A path the leader just cleared may not clear the birds behind: a
  swell has risen since, and at speed the flock trails further behind the leader's line.
- **The score.** Each step scores one point for every whole pixel of speed, times the number of birds in the
  flock. Above the faint line ("the haven", where no swell or reed reaches) the flock rests and scores
  nothing. In the lit band just over the water the leader is skimming: every point counts twice, and the flock
  gathers extra speed (lost again higher up).
- **It gets harder**, up to a limit: the speed rises from 4 to 9 pixels a step over about six minutes, hazards
  come from every 60 steps down to every 18, and the tallest of them grows from 90 to 170 pixels, which is
  exactly up to the haven.
- **The best score** is kept in `$HOME/.config/rio/games/riskybirds.score`, as Kulki's is.

## Menu and keys

| | |
|---|---|
| Up, Down (or `W`, `S`) | Climb, dive, while held. |
| The pointer's button, held in the field | Steers towards the pointer's height. |
| Space, Return | Starts the flight, flies on after a pause, starts a new flight after one is over. |
| `P`; Game, Pause | Pauses, and flies on. |
| `N`; Game, New | A new flight, waiting for Space. |
| `Esc` | Pauses, and shuts the menu and the help. |
| Game, Close | Ends the program. |
| Help, How to play | The rules in short, in a popup; the flight is paused under it. |

The flight is also held while a menu is open. The toolkit does not tell a program that its window lost the
keyboard, so the game cannot pause by itself then.

## How it is made

`src/riskybirds.c` is the simulation, with no drawing, no files and no clock, host-tested
(`test/riskybirds_test.c`). One call is one step of a thirtieth of a second. Every length is a whole number
of 1/256 pixel and the chance is a seeded source, so a seed and the same steering give the same flight on
every machine: the tests fly one twice and compare it byte for byte. `riskybirds_steps_due` is the fixed
step's clock: the window gives it the time that passed and makes the steps it answers, at most four after a
stall (the rest is dropped, so a slow machine sees the game slow down, not leap).

`src/riskybirds_main.c` is the window. It waits for events exactly until the next step is due. A picture is
made only after a step, of the field alone (everything in it moves, so it is drawn whole: one fill and a few
dozen triangles and rectangles); the line under it is drawn only when its words change, and the menu bar only
with the menu. Nothing is drawn while the flight is paused or over. Everything is the canvas's shapes in the
look's colours (`look_ink`, `look_grey`, `look_field`) and the accent; the sky is the window's own glass.
There are no bitmaps.

The seeded source of chance and the score file are Kulki's (`../kulki/src/dice.c`, `scorefile.c`) until a
shared games kit owns them.

```
bazel test //userland/ui/apps/games/riskybirds/...
./build_board.sh          # out/rio-riskybirds for the board
```
