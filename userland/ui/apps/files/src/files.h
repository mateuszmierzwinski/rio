/* files — what the Files program shows and where (Matt 2026-12-23: real
 * programs on the desktop): a folder's entries in order, paths joined and
 * walked up safely, the icon grid's layout and what is under the pointer,
 * and the back/forward history. Pure; reading the disk is files_io.c.
 *
 * Names come from the disk and can be anything a filesystem holds: each is
 * cut to its room, a path that would not fit is refused, and a name is only
 * ever joined to the folder it was listed in. */
#ifndef RIO_FILES_H
#define RIO_FILES_H

#include <stdbool.h>
#include <stdint.h>

#include "filekind.h"

#define FILES_MAX 512u   /* entries shown of one folder; more are counted, not kept */
#define FILES_NAME 128u
#define FILES_PATH 512u
#define FILES_HISTORY 16u

struct files_entry {
    char name[FILES_NAME];
    bool dir;
    uint64_t bytes;
};

struct files_list {
    struct files_entry e[FILES_MAX];
    uint32_t n;
    uint32_t more; /* entries the folder has past FILES_MAX */
};

/* Folders first, then files, each by name (bytes compared, capitals first). */
void files_sort(struct files_list *l);

/* dir/name into out (FILES_PATH). False, with out empty, for a name that is
 * empty, "." or "..", holds a '/', or a result that does not fit. */
bool files_join(const char *dir, const char *name, char *out);

/* The folder a path is in, into out (FILES_PATH): "/" for "/" and for
 * anything directly under it. */
void files_parent(const char *path, char *out);

/* The icon grid: its place in the window, a cell's size, how far it is
 * scrolled down. */
struct files_grid {
    int32_t x, y, w, h;
    int32_t cell_w, cell_h;
    int32_t scroll;
};

int32_t files_columns(const struct files_grid *g);

/* Where entry i's cell is in the window (it may be scrolled out of sight). */
void files_cell(const struct files_grid *g, uint32_t i, int32_t *x, int32_t *y);

/* The entry (of n) whose cell holds window point (x, y), or -1: outside the
 * grid, or on no entry. */
int32_t files_entry_at(const struct files_grid *g, uint32_t n, int32_t x, int32_t y);

/* The furthest the grid can scroll with n entries (0 when they all fit),
 * and a scroll held inside that. */
int32_t files_scroll_max(const struct files_grid *g, uint32_t n);
int32_t files_scroll_clamp(const struct files_grid *g, uint32_t n, int32_t scroll);

/* The folders visited: going somewhere new forgets what was ahead. */
struct files_history {
    char path[FILES_HISTORY][FILES_PATH];
    uint32_t n, at;
};

void files_visit(struct files_history *h, const char *path);
/* The folder back or forward of here, or NULL at that end. */
const char *files_back(struct files_history *h);
const char *files_forward(struct files_history *h);

/* A size as people read it ("0 B", "1.5 KB", "12 MB"), into out (room
 * FILES_SIZE_TEXT). */
#define FILES_SIZE_TEXT 28u
void files_size_text(uint64_t bytes, char *out);

/* Files asked to choose for another program (`rio-files -choose ...`): a
 * file to open, a name to save under, or a folder. */
enum files_choose { CHOOSE_NOTHING, CHOOSE_OPEN, CHOOSE_SAVE, CHOOSE_FOLDER };

/* The mode a word names ("open", "save", "folder"), or CHOOSE_NOTHING. */
enum files_choose files_choose_of(const char *word);

/* A key typed into the name to save under (room FILES_NAME): a printable
 * character but '/' is added while it fits, BackSpace takes the last away.
 * True when the key was the name's, changed or not. */
bool files_name_key(char *name, uint32_t keysym);

/* What choosing now would give, into out (FILES_PATH): the folder itself, the
 * folder's file `name` (the one selected to open, or typed to save under).
 * False when there is nothing to give yet: no name, or one that cannot be. */
bool files_choice(enum files_choose mode, const char *dir, const char *name, char *out);

/* ── what the right-click menu does (Matt, 2026-12-29) ───────────────────── */

/* The last name of a path ("/" for "/"). */
const char *files_leaf(const char *path);

/* A name for something new beside others: `name` itself for attempt 0, then
 * "name 2", "name 3" with the number before the last dot of a file's name
 * ("notes 2.txt"). Into out (FILES_NAME); cut to fit. */
void files_free_name(const char *name, uint32_t attempt, char *out);

/* What a thing is called in Details: "Folder", a kind by its name's ending
 * ("Text file", "Picture", "Film", "Sound", "Archive", "Program source"), or
 * "File". By the name alone; the contents are not looked at. */
const char *files_type(const char *name, bool dir);

/* The program a file named `name` is opened with, when it is not the
 * editor's: a film or a sound is VLC's, a WAV recording the Sound Recorder's. NULL for every other file. */
const char *files_opener(const char *name);

/* What opening a file does, told from what the file holds (plan E5.8: "a
 * file's kind is told from its first bytes, as file(1) does, and the file
 * manager opens it with the program for that kind"). */
enum files_open {
    FILES_OPEN_WITH,   /* the program named */
    FILES_OPEN_AS_TEXT, /* the text editor */
    FILES_OPEN_NOTHING, /* nothing opens it: a program, an archive, a document, data */
};

struct files_opening {
    enum files_open how;
    const char *program; /* FILES_OPEN_WITH's; NULL otherwise */
};

/* Archives (plan E5.17): the program that lists, extracts and makes them. */
#define FILES_ARCHIVES "/usr/bin/rio-archive"
#define FILES_COMPRESS_KINDS 7u

/* The kinds of archive the menu's "Compress" offers, as the archive program
 * names them ("zip", "7z", "tar.gz", ...); NULL past the last. */
const char *files_compress_kind(uint32_t index);

/* Whether a file is an archive or a packed file: by what its first bytes
 * say, and by its name for .lzma alone, whose bytes do not say. */
bool files_is_archive(enum filekind kind, const char *name);

/* How the file named `name` whose content is `kind` is opened. **The content
 * chooses**: a film named notes.txt goes to VLC and a text named film.mp4 to
 * the editor. The name is asked only when the content says nothing
 * (FILEKIND_UNKNOWN: a film cut off before its first header, a file that
 * could not be read), and then only for the programs `files_opener` knows;
 * it never turns a file into something that is run. Scripts and programs
 * are never run by opening them. */
struct files_opening files_opening_of(enum filekind kind, const char *name);

/* The foot's words about what is shown: "12 objects", "1 object", and with
 * one picked out "12 objects, 1 selected". Into out (room FILES_COUNT_TEXT). */
#define FILES_COUNT_TEXT 64u
void files_count_text(uint32_t objects, bool selected, char *out);

/* A copied file or folder as the clipboard's text, a line "file://<path>",
 * and that line read back. False for a path that does not fit, or text
 * that is not such a line (somebody's words: nothing to paste here). */
#define FILES_CLIP (FILES_PATH + 16u)
bool files_clip_text(const char *path, char *out);
bool files_clip_path(const char *text, char *out);

/* **Disks that wait to be opened** (Matt, 2026-12-29: a disk is mounted "on
 * first open ... in files or desktop", not when it is plugged in). The
 * kernel's list (/proc/disks) names them: each partition with a filesystem,
 * of a disk it calls removable, that is not mounted. Under "Volumes" they
 * are shown beside the disks that are open, and opening one mounts it. */
#define FILES_WAITING 8u

struct files_waiting {
    char volume[24];      /* the kernel's name for it ("sdb1"): what it is mounted by */
    char shown[FILES_NAME]; /* its label, or that name without one; once mounted, its folder's name under /volumes */
    bool mounted;         /* open already: a folder like any other, listed here because the kernel's
                           * /volumes has no entry for what is mounted in it */
};

uint32_t files_waiting_disks(const char *proc_disks, struct files_waiting out[FILES_WAITING]);

/* Where the list says volume `name` is mounted, into `at`. False when it is not. */
bool files_mounted_at(const char *proc_disks, const char *name, char at[FILES_PATH]);

#endif
