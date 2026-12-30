# rio-calc

Calculator (plan E5.1: a calculator on the native toolkit). A display and a grid of keys, in a window of libui.

```
rio-calc
```

| In the window | |
|---|---|
| The menu bar | **File**: Close. **Edit**: Copy (the display's text to the clipboard). |
| The display | The number being typed or the last result, at its right edge; a text too wide for it is drawn smaller. |
| The keys | `C ⌫ % ÷` / `7 8 9 ×` / `4 5 6 −` / `1 2 3 +` / `± 0 . =`. A key shows pressed while the button is down on it, and is pressed when the button comes up on it; moved off it first, nothing happens. |

| On the keyboard | |
|---|---|
| `0`–`9`, `.` or `,` | The number (the keypad's keys too). |
| `+` `-` `*` (or `x`) `/` | The operators. |
| `Enter` or `=` | The result. |
| `%` | Percent. |
| `BackSpace` | Takes back the last digit typed. |
| `Escape`, `Delete` or `c` | Clear (Escape first shuts an open menu). |
| `Ctrl+C` | Copy. |

Sign change (`±`) has no key of the keyboard.

**How it reckons.** As a desk calculator: left to right with no precedence (`2 + 3 × 4 =` is 20), `=` pressed
again does the last operation again (`2 + 3 = =` is 8), an operator pressed after another takes its place, and
`2 + =` uses what is shown as the right side (4). `%` makes what is shown its hundredth; after `+` or `−` it is
that share of the left side (`200 + 10 %` shows 20, `=` then 220). Numbers are decimal, not binary floating
point: `0.1 + 0.2` is `0.3`. The display holds 12 digits, the whole part and the places together; a result with
more places is rounded half away from zero (`2 ÷ 3` is `0.66666666667`), and one whose whole part is longer
shows `Too large`. A division by zero shows `Cannot divide by zero`. Either stays until Clear.

**How it is made.** `src/calc.c` is the part with no window, host-tested: a number is a whole count of digits
and how many of them stand after the point, worked on in 128-bit integers, with no allocation; the keys go in
(`calc_press`), the display's text comes out (`calc_text`), and a keyboard's keysym is turned into a key
(`calc_key_of`). `src/calc_main.c` is the window: the display, the keys, the menu (`ui_menu`), the clipboard
(`userland/ui/protocol/clipboard.h`).

**Build and test.**

```
bazel build //userland/ui/apps/calc/...     # the host build: keeps the window compiling
bazel test //userland/ui/apps/calc/...      # calc_test: the arithmetic and the keys
sh userland/ui/apps/calc/build_board.sh     # out/rio-calc for the board (riscv64, static)
```

**Not yet:** no Paste; no memory keys; no square root or other functions; no thousands separators; the window
does not resize.
