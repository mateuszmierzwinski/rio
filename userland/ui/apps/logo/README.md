# rio-logo: Logo

A place for a child of eight to twelve to learn programming by moving a
turtle. The operator's wish (2026-12-30): "to learn coding by kids, moving
turtle by code, having tasks there and tutorials for kids, like draw a
circle, draw a square, draw a house etc with tutor", and later the same day
"use only english" and "it should support both classic and c-like".

The Logo language and turtle graphics are common property. Everything else
here is RIO's own: the tutor (Quill, a quokka drawn in code), the lesson
texts, the tasks, the pictures and the window.

    rio-logo [program.logo | program.clogo]
    rio-logo -version

## The window

    +---------------- menu bar ---------------------------------------+
    | the field (the turtle draws here)  | the tutor: title and stars |
    |                                    |  Quill   | speech bubble   |
    |                                    |  five buttons              |
    | Clear  Speed: Step Slow Fast At once  Next step  (coordinates)  |
    | > the command line                 | Program  style  Run  Stop  |
    | the log                            | the program editor         |
    +------------------------------------+----------------------------+

- **The field.** 640 by 400 steps, (0, 0) in the middle, a step a pixel. The
  turtle is seen from above; its head shows where it goes and the dot on its
  shell is the pen's colour (a ring when the pen is up).
- **Speed.** *Step*: one move, then it waits for *Next step*. *Slow*: every
  move is walked (about 330 steps a second). *Fast*: the picture grows a
  slice at a time. *At once*: no waiting, `wait` included.
- **The command line** runs one line at once. Up and Down bring earlier
  lines back. The log under it shows what was run, what `print` wrote and
  what went wrong.
- **The editor** holds longer programs. *Run* starts the program with no
  value remembered from before; a line typed under the field knows the words
  (or functions) the editor's program teaches.
- **The style switch** (*Classic Logo* / *C-like*, also in View) sets how
  the editor and the command line are read, and the words of the tutor, the
  hints, the errors and the help page.
- **Menus.** File: New, Open, Save, Save as, Save picture as PNG, Quit.
  Turtle: Run, Stop, Clear, the four speeds, Next step. Lessons: the list,
  next, previous, free play. View: the style, the grid, the coordinates.
  Help: one page of everything the turtle understands in the style in use.
- **Keys.** Enter runs the line. F5 or Control+R runs the program. Escape or
  Control+. stops. Control+S, O, N, L, G, Q: save, open, new, lessons, grid,
  quit. Control+E goes between the line and the editor, Tab from the line to
  the editor. Control+Space is Next step. F1 is the help page.

## The two styles

Two front ends write the same compiled steps (`program.h`), so the turtle,
every bound, Stop, and the drawing check are one and the same.

### Classic Logo (`lex.c`, `compile.c`)

| | |
|---|---|
| The turtle | `forward`/`fd`, `back`/`bk`, `left`/`lt`, `right`/`rt`, `penup`/`pu`, `pendown`/`pd`, `home`, `clearscreen`/`cs`, `clean`, `hideturtle`/`ht`, `showturtle`/`st`, `setpencolor`/`setpc` (0 to 15, a colour word, or `[r g b]`), `setpensize`, `setxy`, `setheading`/`seth`, `fill`, `wait` |
| Forms | `repeat n [ ]` with `repcount`, `if cond [ ]`, `ifelse cond [ ] [ ]`, `to name :a :b ... end`, `stop`, `output`/`op`, `make "name value`, `:name`, `print` |
| Values | numbers, `"words`, `[lists]` (to print, and as a colour); `+ - * /` with precedence and round brackets, `< > =`, `random`, `sqrt`, `sin`, `cos`, `xcor`, `ycor`, `heading` |

Names are matched without regard to case. `;` begins a comment. A minus
with a space before it and none after begins a new value (`setxy 10 -5`).

Not there: `label`; lists as data (`first`, `item`, `sentence`); `local`
(a taught word's inputs are its only own names; `make` on any other name
is shared by all); words seeing their caller's inputs; `run`.

### The C-like style (`clex.c`, `cfront.c`)

    program    := { function | statement }
    function   := type NAME "(" [ "void" | type NAME { "," type NAME } ] ")" block
    type       := "void" | "int" | "float" | "double"
    block      := "{" { statement } "}"
    statement  := block | ";" | declaration ";" | simple ";"
                | "if" "(" value ")" statement [ "else" statement ]
                | "for" "(" [ declaration | simple ] ";" [ value ] ";" [ simple ] ")" statement
                | "while" "(" value ")" statement
                | "repeat" "(" value ")" statement
                | "break" ";" | "continue" ";" | "return" [ value ] ";"
    declaration:= ("int" | "float" | "double") NAME [ "=" value ] { "," NAME [ "=" value ] }
    simple     := NAME ( "=" | "+=" | "-=" | "*=" | "/=" ) value | NAME "++" | NAME "--"
                | "++" NAME | "--" NAME | NAME "(" [ value { "," value } ] ")"
    value      := ||  &&  == !=  < <= > >=  + -  * / %  in C's order, then
                  "!" value | "-" value | NUMBER | STRING | NAME | NAME "(" ... ")" | "(" value ")"

The turtle's functions: `move_turtle`, `move_back`, `turn_left`,
`turn_right`, `pen_up`, `pen_down`, `go_home`, `clear_screen`, `clean`,
`hide_turtle`, `show_turtle`, `set_pen_color(RED)` or `(r, g, b)` or a
number, `set_pen_size`, `set_position(x, y)`, `set_heading`, `fill`, `wait`,
`print`, `random`, `sqrt`, `sin`, `cos`, `repcount`, `x_position`,
`y_position`, `heading`. Each is also known by its classic name and short
form (`forward(100);`, `fd(100);`). Colours are constants (`RED`, `BLUE`
...), `true` and `false` are 1 and 0. `//` and `/* */` are comments; a line
that begins with `#` is passed over, so `#include <stdio.h>` does no harm.

**Numbers.** Every value is a number. A value of type `int` is a whole
number: what is put into it (by `=`, an input, `return` from an `int`
function) loses its fraction, and `/` between two whole numbers gives a whole
number (`7 / 2` is 3, `7.0 / 2` is 3.5), as in C. `float` and `double` are
the same thing. `%` is the remainder, also for numbers with a fraction.

**main.** If a function `main` with no inputs exists and the program does
not call it, it runs after the statements that stand outside any function.
Children do not need one.

**A lone `=` in the round brackets of `if`, `while` or `repeat`** is read
as `==`, and the log says so as a hint. It is not an error.

Not there, on purpose: pointers, arrays, structs, `char` and strings beyond
a literal for `print`, `do`, `switch`, `goto`, the `?:` sign, assignment as a
value, `i++` as a value, the preprocessor. Each is refused by name ("a part
of C that the turtle does not use"). Names are matched without regard to
case, as in classic Logo, which real C does not do.

On the command line a missing last `;` is added.

### Mistakes

Every mistake is one sentence a child can act on, with its line, and for a
word that is nearly a known one, which: "Line 2: I don't know how to sqare.
Did you mean square?" (`suggest.c`: edit distance with swaps; one slip for
words up to five letters, two beyond). `message.c` holds the sentences.

## Bounds

A child's program may be anything. Each bound ends the compile or the run
with a sentence; `test/cve_test.c` attacks every one, in both styles.

| What | Bound | Then |
|---|---|---|
| A text | 16384 bytes (`LOGO_TEXT_MAX`) | refused |
| Tokens of both texts | 8192 | refused |
| A word | 32 letters | refused |
| Brackets inside brackets, values inside values | 24 | refused |
| Taught words or functions | 64, with 8 inputs each | refused |
| Names of values | 128 shared; 32 in one function | refused |
| Compiled steps, numbers, kept words | 12288, 1024, 8192 bytes | refused |
| Steps of one run | 4,000,000 | "ran for a very long time" |
| Words calling words | 200 deep | "called itself too many times" |
| Values and loops kept while running | 2048, 256 | "too tangled" |
| Lines the turtle keeps | 20000 | **the run is stopped** with a message; nothing drawn before is dropped |
| A number | past 1e12, or no number at all | "that number does not work" |
| A step, the turtle's place | 10000 a step, 20000 from the middle | clamped |
| Division by zero | | a message |
| `wait` | 600 ticks (ten seconds) | clamped |

**A run never holds the window.** The machine is one that can be put down
and taken up (`logo_run(m, steps, watch)`): the event loop gives it slices
of at most 8 ms (24 ms at *At once*) and looks at the pointer and the keys
between them, so Stop only has to not start another slice. A thread with a
stop flag would have needed the turtle and its list shared under a lock for
no gain.

## The tutor, the lessons, the check

Quill tells each lesson in two or three speech bubbles (*Next*), offers an
example to run with one press (*Run example*), then sets a task. *Hint*
gives up to three hints, the last close to the answer and never the whole
program. *Other style* shows the example as the other style writes it.

A task is checked after every run (silently: only a right answer is told)
and when *Check* is pressed (then a wrong one gets a hint that says in what
way). Stars: three without hints, two after one, one after more; kept in
`$HOME/.config/rio/logo/progress`.

**The drawing is judged, not the program** (`taskcheck.c`, `figure.c`):

1. The child's lines are tidied: lines of no length dropped, lines that lie
   along one another and touch or overlap made one (a side in pieces, drawn
   twice, or walked forth and back is one side).
2. The task's figure is the tidied drawing of the lesson's model answer.
3. Both are moved so their middles meet; the child's is scaled to the same
   size, and where the task allows it turned (every turn that lays its
   longest line along a line of the figure) and flipped.
4. The picture is right when no ink of either lies farther from the other
   than a twentieth of the figure's size, and the size is within the task's
   limits. A circle is judged by its roundness instead; the last task by how
   much was drawn, and that it is not the example again.
5. A task may also ask what the program is made with (a loop, a word of
   one's own, with an input, calling itself, a value under a name, `while`):
   that is read from the compiled program, whichever style wrote it.

A wrong picture gets a verdict: empty, too small, too big, open ("Almost!
The last side does not meet the first. How far should the turtle turn each
time?"), too few lines, too many, the wrong shape, not round.

### The course

| | Lesson | The task |
|---|---|---|
| 1 | Hello, turtle | a line of 100 |
| 2 | Turning | a corner of two lines |
| 3 | Walking backwards | a capital T |
| 4 | Pen up, pen down | a dashed line |
| 5 | A square, the long way | a square of 100 |
| 6 | Again and again | a square of 120, with a loop |
| 7 | A triangle | a triangle of 100, with a loop |
| 8 | A rectangle | 60 by 120 |
| 9 | A staircase | five steps, with a loop |
| 10 | A star | five points, with a loop |
| 11 | A circle | 36 steps of 5, with a loop |
| 12 | A house | a square and a triangle roof |
| 13 | Teach the turtle a word | a word (function) named square |
| 14 | Words that take a number | square with an input, three sizes |
| 15 | A street of houses | three houses in a row |
| 16 | Colours | a square with four colours |
| 17 | A flower of circles | six circles |
| 18 | A number with a name | a square spiral that grows |
| 19 | Let the turtle do the sums | a hexagon from a polygon word |
| 20 | A tree that grows itself | a tree of one's own, by recursion |
| 21 | As long as it is true (C-like only) | a spiral that stops by itself, with `while` |

`test/lessons_test.c` runs every example and every model answer of both
styles through the interpreter: every model answer passes its task's check,
no example solves its task by itself, and every text fits its bubble.

**Free play** has no task and offers four programs to open and change:
Rainbow spiral, Snowflake, Wheel of squares, Fireworks.

## Files

Programs are plain text under `$HOME/Documents/Logo/`: `name.logo` in
classic Logo, `name.clogo` in the C-like style. **The ending says the
style**: opening a file sets the style, and saving gives the file the ending
of the style in use. Files are asked for with Files' chooser
(`rio-files -choose`), as Notepad does.

Nothing is written over a file unasked (Save as on a name that is taken
asks first; Save writes the program's own file), nothing is written through
a symbolic link (a link under the name is refused), and every file is
written beside its name first and renamed into place (`store.c`).
Unsaved changes are asked about before New, Open, an example, a gallery
program and Quit.

## Parts

Each part with no window is one file with its own test:

| | |
|---|---|
| `words` | the turtle's words, short forms, C-like names, colours: the one table |
| `suggest` | "did you mean" |
| `lex`, `clex` | the two styles cut into tokens |
| `program` | the compiled form; `build.c` the builder, `compile.c` classic Logo, `cfront.c` the C-like style |
| `turtle`, `machine` | the turtle and its list; the machine that runs in slices |
| `message` | a mistake in words |
| `runner` | a program run to its end unwatched |
| `figure`, `taskcheck` | the drawing as geometry; the verdict |
| `lessons`, `tutor`, `progress` | the course; what Quill is doing; the stars |
| `store` | files |
| `keys`, `textarea`, `cmdline`, `logbook`, `wrap`, `layout` | the editor, the line, the log, where things stand |
| `shapes`, `quokka`, `fieldview` | drawing: shapes, Quill, the field and the turtle |
| `app` | everything but the window |
| `menus`, `view` | the menu bar; the window's picture on any canvas |
| `logo_main`, `chooser`, `window_ask` | the window itself |

## Drawing and speed

What the turtle drew is kept as a picture of the field's size, each line
added once (`fieldview.c`, as Paint keeps its picture). The turtle is drawn
over a copy of it (the frame), and while it walks only the part of the
field that changed is copied into the window and reported as damage.
Quill's portrait is a picture too, made again only when the face changes.
Nothing is asked of the memory for a frame.

## Build and test

    bazel test //userland/ui/apps/logo/...
    sh userland/ui/apps/logo/build_board.sh        # out/rio-logo, static RISC-V
    ./gen_binnacle.sh userland/ui/apps/logo
    bazel run //userland/ui/apps/logo:render_shots -- <folder>   # the window as PNG files, to look at

## What is not done

- No selection, copy or paste in the editor; a line longer than the editor
  is wide is cut at its edge (there is no sideways scrolling).
- No `label`, and lists only to print and as colours.
- The program has not been seen on the board: its looks were judged from
  `render_shots` pictures made on the host.
