/* settings — what Notepad keeps between runs, as the text of
 * $HOME/.config/rio/notepad.conf:
 *
 *     line_numbers=on
 *     word_wrap=on
 *     indent_with_spaces=off
 *     markdown_preview=off
 *
 * The file is anybody's to edit and is read as such: at most SETTINGS_TEXT
 * bytes of it, a line that says nothing known passed over, a value that is
 * neither "on" nor "off" leaving its setting as it was, and what the text
 * does not say the default. It is written whole to a new file that then
 * takes its place (file.h), its folders made when they are not there. */
#ifndef RIO_EDIT_SETTINGS_H
#define RIO_EDIT_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#define SETTINGS_TEXT 512u  /* more than settings_format writes; a longer file's rest is not read */
#define SETTINGS_PATH 1024u /* a path's room, with its end */

struct settings {
    bool line_numbers;       /* a gutter of them at the left */
    bool word_wrap;          /* long lines broken to the window's width */
    bool indent_with_spaces; /* Tab puts in spaces */
    bool markdown_preview;   /* a Markdown file with larger headings and bold, as rio-edit first showed it */
};

/* Line numbers and word wrap on, the others off. */
struct settings settings_default(void);

/* What `n` bytes of the file's text say, over what `*s` holds. Pure. */
void settings_parse(struct settings *s, const char *text, size_t n);

/* The file's text for `*s` (NUL-ended in `room` bytes): the bytes it needs, as snprintf counts. Pure. */
size_t settings_format(const struct settings *s, char *out, size_t room);

/* The file's path under the home folder `home`; false when it does not fit SETTINGS_PATH. Pure. */
bool settings_path(const char *home, char *path);

/* The defaults with what the file at `path` says over them; the defaults when it cannot be read. */
struct settings settings_load(const char *path);

/* The settings written to `path`; false when they could not be (the file as it was). */
bool settings_save(const char *path, const struct settings *s);

#endif
