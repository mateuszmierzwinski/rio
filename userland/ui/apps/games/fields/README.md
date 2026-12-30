# rio-fields — Quokka Fields

RIO's mine-clearing puzzle (plan E5.9): its own game in the genre, with its own name, look and code.

```
rio-fields
```

| In the window | |
|---|---|
| The menu bar | **Game**: New field; the three sizes, the one that is on marked; Close. **Help**: How to play, shown as a sheet over the game. |
| The strip | At the left the size and the mines left to find (mines less flags), or how the game ended. At the right the clock and this size's best time. |
| The field | Closed cells are raised plates. A **left press** opens one: a number is the count of mines in the cells around it; a cell with none opens those around it, and so on. A **right press** plants a flag or lifts it. A **left press on a number** whose count of flags around it is reached opens the rest of the cells around it (a flag in the wrong place loses). |

**The rules chosen**

- **Sizes**: Paddock 10 x 8 with 10 mines, Meadow 15 x 12 with 30, Outback 24 x 15 with 70.
- **The first opening is never a mine and always opens an area**: the mines are laid at the first opening, none under it nor in the cells around it. That is why a field may hide at most every cell but nine (`fields_most_mines`).
- The game is **won** when every cell without a mine is open (flags are not needed), and **lost** when a mine is opened. After a loss every mine is shown, the one opened and the flags that marked no mine on red.
- **The clock** runs from the first opening to the end, in whole seconds.
- **Best times** are kept a size in `$HOME/.config/rio/games/fields-times` (`/root` without `HOME`), the folders made when they are not there. The file is text, a line `<size> <seconds>` a size; it is written beside itself (`fields-times.new`, synced) and renamed into place, so it is never half written. Anything in it that is not such a line is passed over: a file somebody damaged loses its times, not the game.

**How it is made.** `src/fields.c` is the rules with no window and no file, host-tested: the field, laying the mines, opening and its spreading, flags, the end, and the best-times text there and back. `src/fields_main.c` is the window, on the games' shared kit (`../kit`): the cells are drawn with the canvas's shapes in the look's colours (a flag is a pole and a pennant, a mine a dark glassy burr), and the file is read and written there.

```
bazel test //userland/ui/apps/games/fields/...
./build_board.sh          # out/rio-fields, for the board
```

**Not yet:** no keyboard play; the window does not resize; no entry in the Menu and no membership of the window areas' policy (both are outside this directory, see the plan card).
