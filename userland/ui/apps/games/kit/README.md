# gamekit

What RIO's games share (plan E5.9), written once and compiled into each of them. Not a program.

| File | What it holds |
|---|---|
| `src/gamekit.{h,c}` | A board of square cells (where each stands, which cell a point is in); a glassy round piece, a tile, a dot and the status strip, drawn with the canvas's shapes in the look's colours; a random source seeded from the system (`getrandom`, the clock without it), repeatable from a seed for tests; the choice of the best of several scores, equals at random; and **the computer player's search**: minimax with alpha-beta, one move deep, then two, and so on, **bounded by a count of positions made, not by a clock**, over any game that can list a position's successors (`struct gamekit_rules`). |
| `src/gameshell.{h,c}` | The window a game lives in: the connection, the font, the menu bar (`ui_menu`), the "How to play" sheet (`ui_popup`: lines that cannot be chosen and one row that shuts it), the loop of events with a clock for the game ten times a second. A game gives its menus, its help and four calls (`struct gameshell_game`). Also who plays the second side (two people, or the computer at three strengths) with its menu, and where the strip and a board of eight by eight stand. |

A game's position handed to the search is at most `GAMEKIT_POSITION_BYTES` (72) and is copied by value; a position has at most `GAMEKIT_BRANCHES` (64) successors.

```
bazel test //userland/ui/apps/games/kit/...
```

`gamekit_test` covers the cells and the points in them, the pictures' bounds, the random source, and the search on a game small enough to know the answers of (sticks taken from a heap), with its node limit. `gameshell_test` covers the opponent's choices and the places of a game's parts; the window itself needs a display server and has no test here.
