# rio-crownhop — Crownhop

RIO's draughts game on a board of eight by eight (plan E5.9): its own game in the genre, with its own name, look and code.

```
rio-crownhop
```

| In the window | |
|---|---|
| The menu bar | **Game**: New game; Two players, or the computer at one of three strengths (the one that is on marked); Close. **Help**: How to play. |
| The strip | Each side's count of pieces, and whose move it is (and that it must jump), or how the game ended. |
| The board | The pieces that may move carry a ring: when a jump is there, only the pieces that must jump. A press picks one up; the squares it may land on then carry a dot, and a press on one moves it. In a chain of jumps each landing is pressed in turn, the piece standing where it has come to. A press anywhere else puts the piece down. |

**The rules chosen** (the common English rules; `src/crownhop.h` says them too)

- Pieces stand and move on the dark squares. **Amber** stands at the foot of the board, moves up it, moves first, and is the person's side; **Teal** is the computer's, or a second person's.
- A man steps one square diagonally forward; a king one square diagonally either way.
- **Jumps are compulsory.** When any jump is there, only jumps are legal. A piece that can jump again from where it landed must go on. Which of several jumps or paths to take is the mover's choice: the longest is not demanded. Men jump forward only.
- **A man that reaches the far row is crowned and its move ends there**, even in the middle of a chain and even if as a king it could jump on.
- **The side to move that has no legal move has lost**: no pieces left, or all of them shut in.
- **A draw**: the same position with the same side to move for the **third time**; or **80 moves of single sides in a row (40 each) with no piece taken and no man moved**.
- **The computer**: *easygoing* takes any legal move; *keen* the move that takes the most pieces now; *shrewd* looks ahead with minimax and alpha-beta (men 100, kings 175, a man more the further it has come and for guarding its back row, a king for the middle), one move deep, then two, up to ten, **until it has made 20000 positions** (`CROWNHOP_NODE_LIMIT`). It does not look for draws by repetition.

**How it is made.** `src/crownhop.c` is the rules, the computer player and what a person's presses choose, with no window, host-tested; the search is the games' shared one (`../kit/src/gamekit.h`). `src/crownhop_main.c` is the window on the shared kit; a piece is a glassy disc, a crown three points on a band, all the canvas's shapes.

```
bazel test //userland/ui/apps/games/crownhop/...
./build_board.sh          # out/rio-crownhop, for the board
```

**Not yet:** the time of the computer's move has not been measured on the board (on the build host 20000 positions took 4 ms at the worst); the person always plays Amber; no taking a move back; no keyboard play; no entry in the Menu and no membership of the window areas' policy (both are outside this directory).
