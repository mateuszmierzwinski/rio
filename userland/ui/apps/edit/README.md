# rio-edit

Notepad (plan E4.12, P1.7): RIO's text editor, in the native toolkit. It edits plain text files, and shows the words
of Markdown, HTML, CSS and some programming languages in colours. Everything is set in **one monospaced font at one
size**: colour is the only thing that tells a comment from a keyword. Nothing is hidden, moved or rewritten; the
text on the page is always exactly the file's characters.

```
rio-edit [file]
rio-edit -version
```

A file named when it is started is opened; a name that is no file yet becomes the name of a new text, made when it
is first saved. With no name it starts empty and untitled.

| In the window | |
|---|---|
| The title | `<file> - Notepad`, a `*` after the name while there are unsaved changes; `Notepad` for a text with no name yet. |
| The menu bar | **File**: New, Open..., Save, Save as..., Close. **Edit**: Undo, Redo, Cut, Copy, Paste, Select all, Duplicate line, Find..., Find next, Find previous, Replace..., Go to line... **View**: Line numbers, Word wrap, Indent with spaces, Markdown preview styling (each marked when on), Language... |
| The line numbers | A column at the left, as wide as the last line's number needs (two digits at least). A line's number stands at its first row only; the caret's line has its number in full ink. A press on a number puts the caret at that line's start; a drag down the numbers selects whole lines. |
| The text | The caret's line is faintly marked. Beside `(` `)` `[` `]` `{` `}` the caret marks that bracket and the one that answers it. A right click opens Cut, Copy, Paste, Select all. |
| Word wrap | On: lines are broken at blanks to the window's width. Off: every line is one row, and the page moves sideways to follow the caret, or with Shift and the wheel. |
| The scroll bar | The thumb is dragged; a press beside it moves a screen. The wheel moves three rows. |
| The find bar | Under the text while it is open: the words to find, how many there are and which is shown (`3 of 17`), buttons for the one before, the next, whether capitals count (`Aa`) and to shut it; with Replace a second row: the words to put in, Replace and All. |
| The status line | `line:column`, how many characters are selected, the language, whether lines are wrapped, the file's line ends (LF or CRLF); at the right, what the editor has to say (saved, refused and why). |
| The sheets | Asked before New, Open or Close would lose unsaved changes: Save (Return), Don't save (D or N), Cancel (Escape). "Go to line" is the same card with a box for the number. |

Open and Save as ask for the file with Files' chooser (`rio-files -choose open|save`), as Sound Recorder does; the
window waits for it.

## Keys

| Key | |
|---|---|
| Arrows | A character left or right, a row up or down (rows as wrapped, keeping the column) |
| Control + Left / Right | The start of the word before, the end of the word after |
| Home / End | The row's start and end (the whole line's when lines are not wrapped); with Control the text's |
| Page Up / Page Down | A screen up or down |
| Shift with any of these | Selects from where the caret was |
| Return | A new line that begins with the blanks the line before it begins with |
| Tab | A tab, or with "Indent with spaces" the spaces up to the next stop of four. With lines selected: they move in by one step |
| Shift + Tab | The caret's line, or the selected lines, move out by one step (a tab, or up to four spaces) |
| BackSpace, Delete | As they say; with a selection they erase it |
| Control + A | Select all |
| Control + X / C / V | Cut, copy, paste through the desktop's clipboard |
| Control + Z, Control + Y (or Control + Shift + Z) | Undo, redo |
| Control + D | The caret's line (or the lines selected) once more under itself |
| Control + G | Go to line: type its number, Return goes there, Escape leaves |
| Control + F | Find: the search follows the typing; what was selected in one line is what to find |
| F3 / Shift + F3 | The next match, the one before; past the text's end the search goes round and says so |
| Control + H | Replace: the find bar with its second row |
| Control + I | Whether capitals count in the search (off at first) |
| Control + S / O / N / W | Save, Open..., New, Close |
| Escape | Shuts an open menu; else the find bar; cancels a sheet |

While the keys are the find bar's (after Control + F or H, until a press in the text): Return or Down is the next
match, Shift + Return or Up the one before; Tab goes to the other box; in the second box Return replaces the match
shown and goes on, Control + Return replaces all of them (**one step for undo**); Control + V pastes into the box.
Other Control keys still do to the text what they always do.

The pointer: a press puts the caret, a drag selects (the page follows past its top and foot), a press with Shift
selects to there, a double click takes the word.

## Languages

Chosen by the file's name, and changed for the text that is open with View, Language... (a list, the one in use
marked). A new name (Save as) chooses again.

| Language | Files | Coloured |
|---|---|---|
| Plain text | everything else | nothing |
| Markdown | `.md` `.markdown` | headings (the whole line), `*emphasis*`, `**strong**`, `` `code` `` and fenced blocks, list markers, quotes, a link's text; Markdown's own marks and a link's address dimmed |
| HTML | `.html` `.htm` `.xhtml` `.xml` `.svg` | tags, attribute names, attribute values (quoted or not), comments, entities, the doctype (and `<?...>`); **inside `<style>` the text is coloured as CSS, inside `<script>` as JavaScript** |
| CSS | `.css` | selectors, properties, numbers with their units, `#colours`, strings, comments, at-rules, `!important` |
| JavaScript | `.js` `.mjs` `.cjs` `.jsx` | comments, strings and template literals, numbers, keywords, built-in names |
| JSON | `.json` | keys, strings, numbers, `true` `false` `null` |
| C / C++ | `.c` `.h` `.cc` `.cpp` `.cxx` `.hh` `.hpp` `.hxx` | comments, strings and characters, numbers, keywords, types, preprocessor lines (a backslash carries one on; `<file>` after `#include` is a string) |
| Go | `.go` | comments, strings, raw strings, numbers, keywords, built-in names |
| Python | `.py` | comments, strings, triple-quoted strings, numbers, keywords, built-in names |
| Shell | `.sh` `.bash` `.zsh` `.bashrc` `.profile` | comments, strings, `$variables`, numbers, keywords, a few commands |
| Settings (key = value) | `.conf` `.ini` `.cfg` `.toml` `.yaml` `.yml` `.properties` `.env` | `#` comments (and `;` as a line's first character), the key before `=` or `:`, `[sections]`, strings, numbers, `true`/`false`/`yes`/`no`/`on`/`off` |

What runs over lines: block comments (C, C++, Go, JavaScript, CSS), HTML's comments, tags and quoted values, Go's
raw strings, JavaScript's template literals, Python's triple quotes, a shell's quotes, Markdown's fenced blocks, a
preprocessor line ended with a backslash, and the place in a style sheet (selector, property or value). Any other
string that is not closed ends with its line.

**Known simplifications.** There is no bold: the system has one weight of the monospaced font, so colour alone
styles (strong text in Markdown is an ink of its own). A JavaScript regular expression is not told from division,
so quotes inside one start a string that ends with the line; a template literal is one string whatever its `${}`
holds. A shell's here-documents are not recognised (an apostrophe in one opens a string). Python's string prefixes
and decorators, C's raw strings and a string continued with a backslash at a line's end are not known. CSS nested
inside a rule's braces is read as declarations. In a settings file a value without quotes is plain. Brackets are
matched as they stand in the text, also those inside strings and comments, and no further than 64 KiB away.

**Markdown preview styling** (View, off unless switched on) shows a Markdown file as rio-edit first did: headings
larger and bold, strong text bold, code on a tinted ground, quotes with a bar, rules drawn across, list items'
rows hanging under their text, in a proportional font. It applies to Markdown files only; every other language
looks the same with it on. What it styles and what it leaves:

| Styled | How |
|---|---|
| `#` to `######` headings | Bold, larger by level; the `#` dimmed |
| `*emphasis*`, `_emphasis_` | **A colour of its own: the system has no italic font.** The marks dimmed |
| `**strong**`, `__strong__`, `***both***` | Bold (and the colour for both) |
| `` `code` `` (runs of up to eight backticks) | The monospaced font on a tinted ground; nothing inside it is styled |
| Fenced blocks, `` ``` `` or `~~~` | The monospaced font, the block tinted from edge to edge; a fence never closed reaches the file's end |
| `-`, `*`, `+`, `1.`, `1)` list items | The marker coloured; the item's wrapped rows hang under its text |
| `>` quotes (nested too) | A bar at the left and a faint tint; rows hang under the text |
| A link: text in square brackets, then its address in round ones | The text coloured, the address and the brackets dimmed |
| `---`, `***`, `___` rules | The characters dimmed and a line drawn from them to the page's edge |
| `\*` escapes | The backslash dimmed, the character after it only itself |

**Not recognised in Markdown** (shown as the plain text it is, coloured or styled): headings underlined with `===`
or `---` (the second shows as a rule), code blocks made by indenting, tables, HTML, reference links and footnotes,
`<autolinks>`, images (an image's brackets are read as a link's), task boxes, strike-through, emphasis that runs over
a line's end, and a fenced block inside a quote. Emphasis is matched more simply than CommonMark does: a mark
closes at the next run of the same character and length that has text right before it, `_` not inside a word; a
run of four or more is only itself. A code span that takes an emphasis's closing mark ends the emphasis with it.

### How the colours are found

`syntax.h` is the contract: a line goes in with one word of state (what the lines before it left open), and out
come the spans to colour and the word for the next line. The word is kept with each line (as the Markdown state
was), so a change scans its own line again and then the lines after it only while their word differs.

- **One engine** (`syn_code.c`) reads C, Go, JavaScript, JSON, Python, the shell and settings files, each from a
  table (`syn_tables.c`): its keywords and built-in names, how its comments and strings begin and end, which
  strings run over lines, and a few switches. Its state is one byte of what is open (a block comment, a quote, a
  triple quote, a preprocessor line) and one byte of which quote.
- **Three scanners of their own**, where a table cannot say it: Markdown (`syn_markdown.c`, the classes of what
  `markdown.c` finds), HTML (`syn_html.c`: where the line ends, the open tag's element, the value's quote, and in
  its upper bits the state of the CSS or JavaScript inside it) and CSS (`syn_css.c`: the place, an open comment,
  an at-rule's prelude).
- **Hostile text.** Every scanner is one pass over the line: it never reads past the line's end, every step takes
  at least one byte, and a search for a closing mark is paid for by the bytes it passes. A line's first 4096
  spans are coloured; the state after it is right all the same. `syntax_test` scans a megabyte of each of some
  fifty hostile patterns in every language and fails if one takes a second (each takes some milliseconds);
  `syntax_hostile_test` feeds every scanner random bytes from random states and thousands of nested quotes,
  comments, `<`, brackets and the like, and asks only that the spans are in bounds and in order, that the scan
  ends, and that the bytes after the line change nothing. Both, and every other test, pass under
  `-fsanitize=address,undefined` (run by hand; Bazel's run is the plain build).

## Settings

Line numbers, word wrap, indent with spaces and the Markdown preview styling are kept in
`$HOME/.config/rio/notepad.conf`, written when one of them is switched:

```
line_numbers=on
word_wrap=on
indent_with_spaces=off
markdown_preview=off
```

The file is anybody's to edit: a line that says nothing known is passed over, a value that is neither `on` nor
`off` leaves its setting as it was, what the file does not say is the default (the first two on, the others off),
and only its first 512 bytes are looked at (a file that is not UTF-8 text says nothing at all). It is written
to a new file that then takes its place. The language
is not kept: it is the file's.

## Limits

- **16 MiB** is the largest file opened and the longest the text may grow; a larger file is refused with a message.
- A file that is **not UTF-8, or holds a NUL byte, is refused** with a message and never changed. So is what the
  clipboard holds when it is not UTF-8 text.
- **Line ends are kept**: a file found with CR LF is written with CR LF. A file that mixes them is written with
  the kind most of its lines have.
- **Undo is bounded**: at most 32 MiB of changed text and 16384 steps are remembered; past either, the oldest
  steps are forgotten. Typing is undone a word at a time, erasing one character after another as one step.
  Replace all, moving lines in or out and duplicating are one step each.
- The clipboard holds 64 KiB: a larger selection is not copied (and so not cut), and the status line says so.
- The words to find, and those to put in, are one line of at most 255 bytes each. A search reads the whole text
  once (and once more to count), whatever the words; Replace all is refused when the text would pass 16 MiB.
- A line's first 4096 coloured spans are coloured; what is past them in the same line shows plain.
- A tab's stops are four spaces apart, and a step of indent is a tab or four spaces. There is no setting for the width.
- A new line takes over at most 512 bytes of blanks from the line before it.
- Every change lays its line out again, so a single line of a megabyte makes each keystroke slow (tens of
  milliseconds on a workstation, more on the board); a 16 MiB file takes some seconds to open on the board,
  since every line is scanned and wrapped once.

**Saving** writes a new file beside the one named (`.<name>.<pid>.rio-edit`), makes sure of it on the disk and
renames it over the original, so a failure leaves the file as it was. The file's rights are kept; a link is
followed, so it stays a link. The owner of a file that is not one's own is not kept (the new file is the saver's).

**Not there:** bold or italic text (see above); a horizontal scroll bar (the page follows the caret, and Shift with
the wheel moves it; the toolkit sends no sideways wheel); all matches marked at once (the one shown is selected);
searching with patterns or for whole words; a true submenu for the languages (the toolkit's menu bar has none: the
list opens beside the menu); a blinking caret; a caret that can stand after the blank a wrapped row was broken at
(End puts it before that blank); a choice of fonts, sizes or tab width; code folding, several files in tabs,
several carets; a question before Save as writes over a file that is there; anything on a display server going
away with unsaved changes (the program ends).

## How it is made

Everything that needs no window is pure and host-tested:

| Module | What | Test |
|---|---|---|
| `utf8`, `endings`, `keys` | UTF-8 checked, decoded, encoded; line ends found and turned; what a key types | `text_test` |
| `buffer`, `cursor` | The text: a gap buffer with an index of line starts; a caret's steps by character and word | `buffer_test` |
| `history`, `editor` | Undo and redo with its bounds; the caret, the selection and what is done to them, a range replaced in one step, whole lines selected | `history_test` |
| `find`, `field` | Words found forward and back, counted, all replaced (Knuth, Morris and Pratt: one pass); a box typed into | `find_test` |
| `lines`, `bracket`, `gutter`, `status`, `findbar` | Lines moved in and out, a line number typed; the bracket that answers one; the line numbers' column; the status line's words; the find bar's parts | `lines_test` |
| `settings` | What is kept between runs: read from text however it was edited, written, kept in its file | `settings_test` |
| `wrap` | A line broken into rows, with a measure function of the caller's | `wrap_test` |
| `syntax`, `syn_code`, `syn_tables`, `syn_html`, `syn_css`, `syn_markdown`, `syn_scan` | A line's coloured spans by its language, and the state it leaves | `syntax_test`, `syntax_hostile_test` |
| `markdown`, `style` | A Markdown line's kind and marks; the face, size and ink a class or a mark gives | `markdown_test` |
| `view` | The lines coloured, wrapped or not, and stacked into a page; only what changed laid out again | `view_test` |
| `names`, `scrollbar`, `sheet` | A path's name, title and temporary file; the scroll bar's and the sheets' arithmetic | `names_test` |
| `file` | A text file read whole and written whole (in the test's own temporary folder) | `file_test` |

**The buffer** is a gap buffer: the bytes in one block with a gap where the last change was, and one index entry
a line (where it starts, and two words the view keeps there: its height and the scanner's state before it). A
change costs the index entries after it one addition each; a position's line is a binary search.

The window is `edit_main.c` (keys, pointer, menus, the file), `paint.c` (the picture), `faces.c` (the fonts, and
each character pair's width kept by face and size), `chooser.c` (Files' chooser), `window_ask.c` (the title and
the pointer's shape, asked of the display server directly: libui has no call for either yet). After a keystroke
only the rows that changed are drawn again (all of the page while something is selected, a pair of brackets is
marked or the find bar is open); where the desktop takes a window's content as a list (`RIO_SAY`), every drawing
is of everything and is said.

```
bazel test //userland/ui/apps/edit/...
sh userland/ui/apps/edit/build_board.sh     # out/rio-edit, for /usr/bin on the board
```

The tests are built with `-O2`: two of them time a megabyte of hostile text through every scanner, and measure
the code as it is built for the board.

The program must be a member of the window areas' policy entries, and of the clipboard's, like every window
program; it is not in the Menu or opened from Files until those are told of it.
