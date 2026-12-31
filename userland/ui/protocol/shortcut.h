/* shortcut — a shortcut file (Matt, 2026-12-30: "Shortcut is just a file with
 * .lnk extension same as windows, has it's name inside").
 *
 * A small text file whose name ends ".lnk":
 *
 *     [Shortcut]
 *     Name=Sound Recorder
 *     Target=/usr/bin/rio-recorder
 *     Arguments=-open "/root/My song.wav"
 *     Icon=media
 *
 * `Target` is the program's full path; `Arguments` are split at spaces, a
 * part in double quotes kept whole; `Icon` is one of the desktop's icon
 * names (icons.h, icon_named). A file with no Name is called by its own
 * name without the ending. The Menu shows the shortcuts of ~/.menu, the
 * desktop the ones in its folder, and Files starts one and edits it.
 *
 * Pure but for shortcut_read and shortcut_write. */
#ifndef RIO_SHORTCUT_H
#define RIO_SHORTCUT_H

#include <stdbool.h>
#include <stdint.h>

#define SHORTCUT_ENDING ".lnk"
#define SHORTCUT_NAME 48u
#define SHORTCUT_TARGET 128u
#define SHORTCUT_ARGUMENTS 128u
#define SHORTCUT_ICON 24u
#define SHORTCUT_TEXT 512u /* room for a whole file's text */
#define SHORTCUT_ARGV 8u   /* arguments a shortcut may give its program, at most */

struct shortcut {
    char name[SHORTCUT_NAME];
    char target[SHORTCUT_TARGET];
    char arguments[SHORTCUT_ARGUMENTS];
    char icon[SHORTCUT_ICON];
};

/* Whether a file called `file_name` is a shortcut: it ends ".lnk", letters'
 * case aside, and has something before that. */
bool shortcut_is(const char *file_name);

/* The shortcut that `text` describes, for a file called `file_name` (which
 * names it when the text does not; NULL: no name then). Unknown lines are
 * passed over, a value too long for its room is cut. Every byte of `out` is
 * set, so two reads of one file compare equal. True when it names a target. */
bool shortcut_parse(const char *text, const char *file_name, struct shortcut *out);

/* The file's text for `s` into `out`; how many bytes, 0 when `room` is too small. */
uint32_t shortcut_text(const struct shortcut *s, char *out, uint32_t room);

/* The program's argv: the target, then the arguments, split into `parts`
 * (room SHORTCUT_ARGUMENTS), NULL-ended. `argv` has room for
 * SHORTCUT_ARGV + 2 pointers; arguments past SHORTCUT_ARGV are left out.
 * How many entries before the NULL; 0 when there is no target. */
uint32_t shortcut_argv(const struct shortcut *s, char *parts, const char **argv);

/* The shortcut in the file at `path`: 0, or -1 (it cannot be read, it is
 * longer than SHORTCUT_TEXT, or it names no target: `out` is then what was
 * understood of it). */
int shortcut_read(const char *path, struct shortcut *out);

/* `s` written as the file at `path`, whole or not at all (a new file beside
 * it, then renamed over it): 0, or -1 with errno. */
int shortcut_write(const char *path, const struct shortcut *s);

#endif
