# rio-archive

Archives (Matt, 2026-12-30: "Zip/7zip/tar/bz/gz/xz/lzma archive support"). Shows what an archive holds as folders
to walk, extracts all of it or what is selected, and makes archives. A window of libui.

It links no archive library. All the work on archives is done by libarchive's command-line tools, run as child
processes with their words as an array (`posix_spawn`; never a shell, never `system()`):

| Tool | Path | Stand-in for tests |
|---|---|---|
| `bsdtar` | `/usr/bin/bsdtar` | `RIO_BSDTAR` (a path from the root, else it is not used) |
| `bsdcat` | `/usr/bin/bsdcat` | `RIO_BSDCAT` |

Both paths are constants in `src/tools.h`. Files' chooser (`/usr/bin/rio-files -choose open|save|folder`) asks for
files and folders, as the editor and Paint ask.

```
rio-archive                          the window, empty
rio-archive FILE                     the window, with that archive (what Files runs on a double click)
rio-archive -extract-here FILE       FILE extracted beside itself, with a small progress window
rio-archive -compress KIND PATH...   an archive made beside the first PATH, the same way
```

`KIND` is one of `zip`, `7z`, `tar`, `tar.gz`, `tar.bz2`, `tar.xz`, `tar.lzma`. `--` ends the options, for a file
whose name begins with `-`. The program ends with 0 when done, 1 when something failed, 2 for a command line that
is none, 3 when the work was cancelled.

## The words the tools are run with

| Work | Command |
|---|---|
| List | `bsdtar -cf - --format=mtree --options=!all,type,size,time,link @ARCHIVE` |
| Check the names | `bsdtar -tf ARCHIVE` |
| Extract | `bsdtar -xf ARCHIVE -C FOLDER --no-same-owner --no-same-permissions -v -k [--exclude ^NAME$]... [-- ./NAME...]` |
| Make | `bsdtar -a -cf OUT -C PARENT -v -- NAME...` (OUT's suffix picks the kind) |
| Unpack one packed file | `bsdcat FILE`, its standard output into a new file |

`-P` is never given. `-v` makes bsdtar name each entry on its standard error (`x name`, `a name`); those lines
are counted for the progress line and are not shown. Its other lines are kept, the last four, and shown when it
fails.

## What is extracted where

- **In the window** a folder is asked for; everything, or the selected rows with what is in them, goes there
  under its whole name in the archive.
- **`-extract-here`**: when all of the archive is in one thing at its top (one file or one folder), straight
  into the archive's folder; otherwise into a new folder named after the archive without its suffixes
  (`photos.tar.gz` gives `photos`, then `photos (2)`).
- **A single packed file** (`notes.txt.gz` that holds no tar) becomes `notes.txt`, then `notes (2).txt`. A packed
  file is taken for single when bsdtar finds no archive in it.
- **`-compress`**: the archive is named after the one path packed, whole (`notes.txt` gives `notes.txt.zip`),
  or `Archive` for several; numbered when taken. All paths must be in one folder.

**Nothing that is there is ever written over or removed.** bsdtar extracts with `-k` (a file that is there is
left as it is), and the person is told how many were kept. New folders and unpacked files are made only under a
name nothing has. Cancelling sends the tool SIGTERM and removes nothing already written; the last words say so.

## Safety

| Risk | What is done |
|---|---|
| A name that lands outside the folder ("zip slip"), from the root, or a Windows name with a drive | Before extracting, every name as the archive has it is read (`bsdtar -tf`) and checked (`safe_name`). One bad name refuses the whole extraction and is shown. |
| A link pointing outside the folder | A link whose target is from the root or climbs out with `..` is left out with `--exclude`, and listed. More than 64 of them refuse the extraction. |
| A bomb | The unpacked size is compared with the folder's free room, and with 1000 times the archive's size when over 1 GiB. The person is asked, both numbers shown. |
| A name read as an option or a pattern | Paths get `./` when not from the root; entry names go after `--` with `./`; `*?[]\^$` in a name are escaped for bsdtar's patterns; an exclusion is pinned with `^` and `$`. |
| A wrong suffix | The kind is told by the first bytes, never by the name. A file with no known mark is not opened. |
| A hostile listing | The mtree parser is bounded: lines up to 8192 bytes, names up to 1023, 20000 entries kept (the rest counted: "and N more"), 8 MiB of names; a number that does not fit refuses its line. |
| An archive's names as terminal escapes | What the tool says is shown with bytes that do not print replaced by `?`. |

`test/cve_test.c` attacks each of these.

**Why the names are read twice.** The mtree listing cannot show a hostile name: its writer tidies `/etc/x` and
`../x` into `./etc/x` and `./x` (seen with libarchive 3.8.7). So the check is made on `bsdtar -tf`, which prints
names as they are. This costs a second pass over the archive before every extraction.

## The window

| | |
|---|---|
| The menu bar | **File**: Open archive…, New archive from a file…, New archive from a folder…, Extract all…, Extract selected…, Close. **View**: Sort by name, by size, by date (the one in use is marked). |
| Buttons | Open archive…, Extract all, Extract selected. |
| The path line | The archive's name, then the folders walked into. |
| The list | Name, Size, Date, Kind. A click on a title sorts by it; again turns the order round. Folders come first. A folder's size is that of everything in it. |
| The foot line | The kind, how many entries, the size on disk, the size unpacked, how many rows are selected. |
| The sheet | Over the list while a tool runs (the progress line and Cancel), for the question before a bomb, and for the last words of a piece of work. |

Click selects, Control-click adds or takes away, Shift-click selects a range, Control+A selects all. A double
click on a folder goes in; a double click on the "Up" row, or Backspace, goes out. Return goes into the one
selected folder. Up and Down move the selection. The wheel scrolls. Control+O opens, Control+E extracts all.
Escape shuts a menu, cancels the running tool, or puts the sheet away.

The small window of `-extract-here` and `-compress` is the sheet alone. It closes by itself when the work went
well and there is nothing more to read; it stays for a failure, a cancellation, files that were kept or links
that were left out. Without a desktop the same work runs with its words on the terminal, and a bomb question is
answered with no.

## Building and testing

```
bazel test //userland/ui/apps/archive/...          # every part, and the adversarial cases
sh userland/ui/apps/archive/build_board.sh         # out/rio-archive, static, for the board
./gen_binnacle.sh userland/ui/apps/archive         # the quality gate (from the repository root)
```

The host tests need no bsdtar: the builders, parsers and checks are pure, the runner is tried with `/bin/echo`,
`/bin/cat`, `/bin/false` and `/bin/sleep`, and whole pieces of work run against `test/fake_bsdtar.c`, a stand-in
that answers from a script kept in the "archive" it is given.

## Limits

- An archive is made whole and never edited: there is no "Add".
- Old tar files without the `ustar` mark, cpio, rar and ISO images are not opened, though bsdtar could read them:
  their first bytes are not among the marks looked for.
- Of an archive with more than 20000 entries only the first 20000 are shown and can be selected; Extract all still
  extracts everything.
- "New archive" in the window packs one file or one folder (Files' chooser gives one path); several things are
  packed from Files with `-compress`.
- Sizes are what the archive says of itself. An archive that lies about them is still held by the disk's room.
