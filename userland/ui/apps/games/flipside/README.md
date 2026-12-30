# rio-flipside — Flipside

RIO's disc-flipping game on a board of eight by eight (plan E5.9): its own game in the genre, with its own name, look and code.

```
rio-flipside
```

| In the window | |
|---|---|
| The menu bar | **Game**: New game; Two players, or the computer at one of three strengths (the one that is on marked); Close. **Help**: How to play. |
| The strip | Each side's count of discs, and whose move it is, who had to pass, or who won. |
| The board | A press on a square with a dot lays a disc there. The dots are the legal moves of the side to move; the last disc laid carries a small mark. |

**The rules chosen**

- **Indigo** (the dark discs) moves first and is the person's side; **Pearl** (the light ones) is the computer's, or a second person's at the same machine.
- A disc may be laid only where it closes at least one straight line of the other side's discs between itself and a disc of the mover's own; every disc closed in so, in all eight directions, is turned over.
- A side with no legal move **passes**, and the strip says so. The game is **over when neither side can move**, which may be before the board is full. More discs wins; the same count is a draw.
- **The computer**: *easygoing* takes any legal move; *keen* the move that turns the most discs now (one of the equals at random); *shrewd* looks ahead with minimax and alpha-beta, weighing each square by where it lies (corners most, the squares that give a corner away least) and the moves each side has to choose from, and a finished game by its margin. It looks one move deep, then two, up to eight, **until it has made 20000 positions** (`FLIPSIDE_NODE_LIMIT`), and plays the answer of the deepest look it finished. The bound is a count, not a clock, so the same position always gets the same answer. It waits 450 ms before answering, so that a person sees their own move first.

**How it is made.** `src/flipside.c` is the rules and the computer player with no window, host-tested; the search itself is the games' shared one (`../kit/src/gamekit.h`). `src/flipside_main.c` is the window on the shared kit; the discs and squares are the canvas's shapes in the look's colours.

```
bazel test //userland/ui/apps/games/flipside/...
./build_board.sh          # out/rio-flipside, for the board
```

**Not yet:** the time of the computer's move has not been measured on the board (on the build host 20000 positions took 50 ms at the worst); the person always plays Indigo; no taking a move back; no keyboard play; no entry in the Menu and no membership of the window areas' policy (both are outside this directory).
