# rio-riskybirds

Risky Birds (plan E5.9): RIO's own arcade game, on the native toolkit. A flock crosses the water in one night,
seen from the side, and the player decides how much to risk.

```
rio-riskybirds [-figures]
```

`-figures` (or `RISKYBIRDS_FIGURES` in the environment) says on stderr, once a second: the frames drawn, the
drawing operations a frame (the mean and the most), and the time a frame's drawing took. For measuring on the
board.

## The story

Before the frost the marsh birds leave the Reedhome and cross the Wide Water in one night. The old birds say the
swells are the water remembering every flock it kept, and they call the calm air above "the haven": nothing
reaches a bird there, and it carries nobody across, since the water only draws along those who fly close to it.
Whoever is still in the flock at the Morning Shore is counted at first light.

The game tells it in pictures. The words are a stage's name and one sentence as the stage begins, and the card at
a flight's end.

| Stage | Begins at | What is seen |
|---|---|---|
| The Home Marsh | the start | Dusk: the sun going down behind, the home shore's hills, reed beds, fireflies. |
| Open Water | 50 seconds | The blue hour: the first stars, the last rose at the horizon, an islet now and then. |
| The Storm Front | 2 minutes 20 | Heavy cloud, rain, a light far inside the clouds now and then. |
| The Moon Road | 4 minutes 10 | Deep night: the moon and its road on the water, stars that twinkle, lighthouses. |
| The Morning Shore | 5 minutes 50 | First light: the sun coming up ahead, steep land with trees, reeds again. |

A stage begins with a step of the difficulty (the pace stops rising and the hazards stop growing just before
land comes), turns out of the one before over ten seconds, and its land comes in from the right as it is
reached. The last stage has no end, since the rules have none: a flight ends only when the leader is lost.
The card at a flight's end says how far the flock got: "Lost over open water with five", "Reached the Morning
Shore with eight".

**The opening** is three scenes of the story, shown before the first flight of all and again from Help, The
story. Any key or a press in the picture leaves it. That it was seen is kept beside the best score, in
`$HOME/.config/rio/games/riskybirdsseen.score`, written with the same care (the score file's own code).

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
| Help, The story | The opening again. Any key, or a press in the picture, leaves it. |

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
made only after a step, of the field alone; the line under it is drawn only when its words change, and the menu
bar only with the menu. Nothing is drawn while the flight is paused, or once the picture has settled after its
end (the fall, the splash, the score counted up: five seconds).

The look is in parts of its own, and the rules know nothing of it:

| File | What it holds |
|---|---|
| `lore.{h,c}` | The stages by the flight's steps, their names and sentences, the opening's scenes, the words of a flight's end. Pure. |
| `palette.{h,c}` | Each stage's colours and weather (stars, cloud, rain, fireflies, where the sun and the moon stand), and the blend between two. Pure. |
| `scenery.{h,c}` | What stands along the crossing, from one seed: a cell of a layer always holds the same thing; each layer's pace (parallax); which stage a place belongs to. Pure. |
| `plumage.{h,c}` | A wing through its beat, the beat's pace and the bird's tilt for how it climbs, the small differences between followers. Pure. |
| `motes.{h,c}` | Spray, feathers, sparks: a pool of 48, nothing allocated. Pure. |
| `scene.{h,c}` | What the picture remembers of a flight: the way flown, where each stage began, every bird's wing beat, a lost follower falling, a stray on its way in, the dip at a loss, the score counted up. It follows the simulation and never changes it. Pure. |
| `figures.{h,c}` | The line `-figures` prints. Pure. |
| `brush.{h,c}` | The canvas's shapes, counted; and a peak (a swell, a hill) drawn in bands. |
| `backdrop.c` | The sky, the stars, the sun and the moon, the water's colours: made once for a palette, laid in with one copy a frame. |
| `world_behind.c`, `world_hazards.c`, `world_front.c`, `flock.c` | The layers, in the order they are laid down. |
| `cards.{h,c}`, `opening.{h,c}` | The words over the field, and the opening's scenes. |

Everything is the canvas's own shapes (fills, rounded rectangles, triangles, words, one copy): no bitmaps, no
files, nothing allocated while it runs. A swell is the very triangle the rules test and a reed sways no further
than its own width, so what is seen is what can be hit.

**What a frame costs.** The toolkit's triangle tests sixteen samples of every pixel of its bounding box, so a
large triangle is the dear thing: a tall swell drawn as one triangle cost more than everything else together.
A peak is therefore drawn in bands (rectangles inside, a thin triangle a slope a band). A frame is now 200 to
550 drawing operations where it was about 30, most of them thin rectangles, and takes no longer on the host than
it did (0.9 to 1.1 ms against 0.9 to 1.6); the fullest field the rules allow takes a fifth of the time it took
(2.1 ms against 10). The board's own numbers are not known yet: `-figures` says them.

The seeded source of chance and the score file are Kulki's (`../kulki/src/dice.c`, `scorefile.c`) until a
shared games kit owns them.

```
bazel test //userland/ui/apps/games/riskybirds/...
./build_board.sh          # out/rio-riskybirds for the board
bazel run //userland/ui/apps/games/riskybirds:render_frames -- <directory>
```

The last is for the eye, on the host only: one frame of each stage, of each opening scene, of a whole flight
flown by a careful hand, and of a flight's end, as PNG files; and what a frame costs there, now and as the game
drew before it had a world (`test/before.c` keeps that picture for the comparison). `painting_test` draws the
same pictures into memory and checks that they stay inside their canvas and their budget.
