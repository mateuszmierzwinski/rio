# rio-edit

Text Editor (plan E4.12): a plain text editor of the toolkit that understands Markdown. The text on the page is
always exactly the file's characters. In a Markdown file its structure is shown in place (headings larger, strong
text bold, code in the monospaced face, Markdown's own marks dimmed); nothing is hidden, moved or rewritten.

```
rio-edit [file]
rio-edit -version
```

A file named when it is started is opened; a name that is no file yet becomes the name of a new text, made when it
is first saved. With no name it starts empty and untitled.

| In the window | |
|---|---|
| The title | The file's name, a `*` after it while there are unsaved changes. |
| The menu bar | **File**: New, Open..., Save, Save as..., Close. **Edit**: Undo, Redo, Cut, Copy, Paste, Select all. **View**: Markdown styling, marked when it is on. |
| The text | Wrapped at blanks to the window's width; a word longer than a row is cut where the row is full. A right click opens Cut, Copy, Paste, Select all. |
| The scroll bar | The thumb is dragged; a press beside it moves a screen. The wheel moves three rows. |
| The status line | The caret's line and column, how many lines, whether Markdown is shown, the file's line ends (LF or CRLF); at the right, what the editor has to say (saved, refused and why). |
| The sheet | Asked before New, Open or Close would lose unsaved changes: Save (Return), Don't save (D or N), Cancel (Escape). |

Open and Save as ask for the file with Files' chooser (`rio-files -choose open|save`), as Sound Recorder does; the
window waits for it.

## Keys

| Key | |
|---|---|
| Arrows | A character left or right, a row up or down (rows as wrapped, keeping the column) |
| Control + Left / Right | The start of the word before, the end of the word after |
| Home / End | The row's start and end; with Control the text's |
| Page Up / Page Down | A screen up or down |
| Shift with any of these | Selects from where the caret was |
| Return, Tab, BackSpace, Delete | As they say; with a selection BackSpace and Delete erase it |
| Control + A | Select all |
| Control + X / C / V | Cut, copy, paste through the desktop's clipboard |
| Control + Z, Control + Y (or Control + Shift + Z) | Undo, redo |
| Control + S / O / N / W | Save, Open..., New, Close |
| Escape | Shuts an open menu; cancels the sheet |

The pointer: a press puts the caret, a drag selects (the page follows past its top and foot), a press with Shift
selects to there, a double click takes the word.

## Markdown

Shown for files named `*.md` and `*.markdown`, and switched on or off for any file in the View menu. A file shown
plain is set in one monospaced font.

| Styled | How |
|---|---|
| `#` to `######` headings | Bold, larger by level; the `#` dimmed |
| `*emphasis*`, `_emphasis_` | **A colour of its own: the system has no italic font.** The marks dimmed |
| `**strong**`, `__strong__`, `***both***` | Bold (and the colour for both) |
| `` `code` `` (runs of up to eight backticks) | The monospaced font on a tinted ground; nothing inside it is styled |
| Fenced blocks, `` ``` `` or `~~~` | The monospaced font, the block tinted from edge to edge; a fence never closed reaches the file's end |
| `-`, `*`, `+`, `1.`, `1)` list items | The marker coloured; the item's wrapped rows hang under its text |
| `>` quotes (nested too) | A bar at the left and a faint tint; rows hang under the text |
| `[text](address)` | The text coloured, the address and the brackets dimmed |
| `---`, `***`, `___` rules | The characters dimmed and a line drawn from them to the page's edge |
| `\*` escapes | The backslash dimmed, the character after it only itself |

**Not styled** (shown as the plain text it is): headings underlined with `===` or `---` (the second shows as a
rule), code blocks made by indenting, tables, HTML, reference links and footnotes, `<autolinks>`, images (an image's
`[alt](address)` is styled as a link), task boxes, strike-through, emphasis that runs over a line's end, and a
fenced block inside a quote. Emphasis is matched more simply than CommonMark does: a mark closes at the next run
of the same character and length that has text right before it, `_` not inside a word; a run of four or more is
only itself. A code span that takes an emphasis's closing mark ends the emphasis with it. Strong text inside a
heading looks like the heading (both are bold).

The scanner (`src/markdown.c`) takes one line and what the lines before left open, and is one pass over the line
whatever it holds: every search for a closing mark either finds it or fails once for that kind of mark in the line.
`markdown_test` scans a megabyte of each of some thirty hostile patterns and fails if one takes a second (each
takes a few tens of milliseconds).

## Limits

- **16 MiB** is the largest file opened and the longest the text may grow; a larger file is refused with a message.
- A file that is **not UTF-8, or holds a NUL byte, is refused** with a message and never changed. So is what the
  clipboard holds when it is not UTF-8 text.
- **Line ends are kept**: a file found with CR LF is written with CR LF. A file that mixes them is written with
  the kind most of its lines have.
- **Undo is bounded**: at most 32 MiB of changed text and 16384 steps are remembered; past either, the oldest
  steps are forgotten. Typing is undone a word at a time, erasing one character after another as one step.
- The clipboard holds 64 KiB: a larger selection is not copied (and so not cut), and the status line says so.
- A line's first 4096 styled spans are styled; what is past them in the same line shows unstyled.
- A tab's stops are four spaces of the monospaced font apart. There is no setting for it yet.
- Every change lays its line out again, so a single line of a megabyte makes each keystroke slow (tens of
  milliseconds on a workstation, more on the board); a 16 MiB file takes some seconds to open on the board
  (0.7 s on the workstation), since every line is wrapped once.

**Saving** writes a new file beside the one named (`.<name>.<pid>.rio-edit`), makes sure of it on the disk and
renames it over the original, so a failure leaves the file as it was. The file's rights are kept; a link is
followed, so it stays a link. The owner of a file that is not one's own is not kept (the new file is the saver's).

**Not yet:** find and replace; a blinking caret; a caret that can stand after the blank a row was broken at (End
puts it before that blank); a choice of fonts and sizes; several files in tabs; a question before Save as writes
over a file that is there; anything on a display server going away with unsaved changes (the program ends).

## How it is made

Everything that needs no window is pure and host-tested:

| Module | What | Test |
|---|---|---|
| `utf8`, `endings`, `keys` | UTF-8 checked, decoded, encoded; line ends found and turned; what a key types | `text_test` |
| `buffer`, `cursor` | The text: a gap buffer with an index of line starts; a caret's steps by character and word | `buffer_test` |
| `history`, `editor` | Undo and redo with its bounds; the caret, the selection and what is done to them | `history_test` |
| `wrap` | A line broken into rows, with a measure function of the caller's | `wrap_test` |
| `markdown`, `style` | A line's kind and spans; the face, size and ink they give | `markdown_test` |
| `view` | The lines wrapped and stacked into a page; only what changed laid out again | `view_test` |
| `names`, `scrollbar`, `sheet` | A path's name, title and temporary file; the scroll bar's and the sheet's arithmetic | `names_test` |
| `file` | A text file read whole and written whole (in the test's own temporary folder) | `file_test` |

**The buffer** is a gap buffer: the bytes in one block with a gap where the last change was, and one index entry
a line (where it starts, and two words the view keeps there: its height and the Markdown state before it). A
change costs the index entries after it one addition each; a position's line is a binary search.

The window is `edit_main.c` (keys, pointer, menus, the file), `paint.c` (the picture), `faces.c` (the fonts, and
each character pair's width kept by face and size), `chooser.c` (Files' chooser), `window_ask.c` (the title and
the pointer's shape, asked of the display server directly: libui has no call for either yet). After a keystroke
only the rows that changed are drawn again; where the desktop takes a window's content as a list (`RIO_SAY`),
every drawing is of everything and is said.

```
bazel test //userland/ui/apps/edit/...
sh userland/ui/apps/edit/build_board.sh     # out/rio-edit, for /usr/bin on the board
```

The program must be a member of the window areas' policy entries, and of the clipboard's, like every window
program; it is not in the Menu or opened from Files until those are told of it.
