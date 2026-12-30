# rio-kulki

Kulki, "five in a row" (plan E5.9): RIO's ball-lines puzzle, on the native toolkit. "Kulki" is Polish for
"little balls", the name the genre goes by; the game, its look and its code are RIO's own.

```
rio-kulki
```

## The rules, as implemented

- The board is 9 by 9 cells. Balls have one of seven colours. A new game starts with five balls on the board
  and three announced at the right ("Next").
- **A turn moves one ball.** Press a ball to pick it (a second press lets it go), then press the empty cell it
  is to go to. It goes there only if there is a way through empty cells, stepping sideways and up and down,
  never diagonally. The ball is shown going along the shortest way, cell by cell.
- **No way there:** a cell that cannot be reached is marked red for a moment, the side says "No way there", and
  the turn is not used up.
- **A line comes off** when the ball just placed completes five or more of one colour in a straight line:
  across, down, or on either diagonal. Two lines that cross in that ball come off together, and the ball where
  they cross counts once.
- **The score** for `n` balls taken off at once is `n x (n - 3)`: 10 for five, 18 for six, 28 for seven, 40 for
  eight, 54 for nine.
- **After a move that takes nothing off**, the three announced balls fall on empty cells picked by chance, and
  three more are announced. A falling ball that completes a line takes it off too, and it scores. After a move
  that scores, nothing falls: the player moves again.
- With fewer than three cells empty, as many balls fall as there is room for. **The game is over when no cell
  is empty.**
- **Undo** takes back the last move, once: the board, the score and the announced balls are as they were, and
  the same balls fall on the same cells if the move is made again.
- **The best score** is kept in `$HOME/.config/rio/games/kulki.score` (one line of digits; made with its
  directories when it is not there, written beside itself and renamed into place). A file that says anything
  but a number of at most nine digits counts as no score.

## Menu and keys

| | |
|---|---|
| Game, New (`N`) | A new game. |
| Game, Undo (`U`, Backspace) | The last move taken back. |
| Game, Close | Ends the program. |
| Help, How to play | The rules in short, in a popup; a press shuts it. |
| `Esc` | Lets the picked ball go, and shuts the help. |

## How it is made

`src/kulki.c` is the rules, with no drawing and no files, host-tested (`test/kulki_test.c`): the way a ball
may go (a search outwards from the target), lines in the four directions, the balls that fall, the end, one
step back, and that a seed gives the same game. `src/kulki_main.c` is the window: it asks the rules for the
way, shows the ball along it, and only then makes the move. The window is drawn whole on each change, and said
as a list where the desktop takes one (`ui_draw_begin`).

Two small parts here are meant for a shared games kit and are used by Risky Birds from this directory until
there is one: `src/dice.c` (a seeded source of chance, SplitMix64) and `src/scorefile.c` (the best score's
file, read as untrusted).

```
bazel test //userland/ui/apps/games/kulki/...
./build_board.sh          # out/rio-kulki for the board
```
