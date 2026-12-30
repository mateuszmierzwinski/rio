/* playlist — the Music player's list (plan E4.15): the files in the order
 * they play, which one is current, what comes next and before with repeat
 * and shuffle, and the list as an .m3u file's text and back.
 *
 * Pure: it never opens anything. A path is text and is kept as it was given
 * ("..", links and all): the player only ever opens one for reading, as the
 * person who runs it. An .m3u file is somebody else's bytes: any bytes
 * parse, into at most PLAYLIST_MAX entries of at most PLAYLIST_PATH - 1
 * bytes each, and what is no path (a line with a NUL byte in it, one too
 * long) is left out. */
#ifndef RIO_MUSIC_PLAYLIST_H
#define RIO_MUSIC_PLAYLIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PLAYLIST_MAX 4096u      /* entries, at the most */
#define PLAYLIST_PATH 1024u     /* a path and its NUL */
#define PLAYLIST_NONE (-1)      /* no entry */
#define PLAYLIST_UNMEASURED (-1) /* a duration nobody has looked up yet */
#define PLAYLIST_UNREADABLE (-2) /* a duration that could not be found: not a file that plays */

struct playlist_entry {
    char *path;          /* allocated */
    int64_t duration_ms; /* or PLAYLIST_UNMEASURED, PLAYLIST_UNREADABLE */
};

struct playlist {
    struct playlist_entry entry[PLAYLIST_MAX];
    uint32_t count;
    int32_t current;
    bool shuffle, repeat;
    uint32_t random;             /* the shuffle's generator: the same seed deals the same orders */
    uint16_t order[PLAYLIST_MAX]; /* while shuffling: every entry once, in the order they play */
    uint32_t turn;               /* the current entry's place in `order` */
};

/* An empty list. `seed` is the shuffle's (0 is taken as 1). */
void playlist_init(struct playlist *p, uint32_t seed);

/* Every entry let go; shuffle, repeat and the generator stay. */
void playlist_clear(struct playlist *p);

/* `path` after the last entry. False for no path, an empty or overlong one,
 * a full list or no memory. */
bool playlist_add(struct playlist *p, const char *path);

/* Entry `index` taken out. The current entry stays current wherever it
 * moves to; when it is the one removed, none is current. */
bool playlist_remove(struct playlist *p, uint32_t index);

/* Entry `from` put at `to`, the ones between moving up or down by one. */
bool playlist_move(struct playlist *p, uint32_t from, uint32_t to);

/* Entry `index` made current (a double click). */
bool playlist_set_current(struct playlist *p, uint32_t index);

/* The entry after the current one made current, and its index. In order:
 * the next, and after the last the first when repeating. Shuffling: the
 * next of the dealt order, and when every entry has had its turn a new deal
 * when repeating. PLAYLIST_NONE at the end without repeat (the current one
 * stays) and for an empty list. With none current: the first. */
int32_t playlist_next(struct playlist *p);

/* The entry before: in order, or back along the dealt order. At the start
 * it is the last when repeating in order, else it stays. */
int32_t playlist_previous(struct playlist *p);

/* Shuffle on deals a new order that begins with the current entry. */
void playlist_set_shuffle(struct playlist *p, bool shuffle);

/* The duration of every entry with this path. */
void playlist_set_duration(struct playlist *p, const char *path, int64_t duration_ms);

/* The first entry whose duration nobody has looked up, or PLAYLIST_NONE. */
int32_t playlist_first_unmeasured(const struct playlist *p);

/* A line of an .m3u file as a path: as it is when it begins with '/', else
 * after `dir` and a '/'. False when it does not fit PLAYLIST_PATH. */
bool playlist_resolve(const char *dir, const char *line, char out[PLAYLIST_PATH]);

/* The entries of an .m3u file's `n` bytes added: a path a line, LF or CRLF,
 * blanks around it dropped, empty lines and lines beginning with '#' left
 * out, a leading byte-order mark passed over; relative paths are resolved
 * against `dir`. How many were added (the list may fill first). */
uint32_t playlist_parse_m3u(struct playlist *p, const char *bytes, size_t n, const char *dir);

/* The list as an .m3u file's text in `out` (NUL-ended when room is not 0),
 * as snprintf counts: the bytes it needs, of which room - 1 at most are
 * there. An entry whose path could not be read back as one (a line's end
 * in it, a '#' first) is left out. */
size_t playlist_write_m3u(const struct playlist *p, char *out, size_t room);

#endif
