/* clipboard — the desktop's clipboard: one text, in a named area every
 * window program may map (`CLIPBOARD_DEVICE`). No server stands between: a
 * program that copies writes the text there, a program that pastes reads it.
 *
 * `changes` is odd while a writer is in it. A reader copies, and reads
 * `changes` again: the copy counts when it was even and is unchanged. What
 * the area says is another program's word: a reader bounds the length by
 * the area and by its own room, whatever is written there. */
#ifndef RIO_CLIPBOARD_H
#define RIO_CLIPBOARD_H

#include <stdint.h>

/* A C++ program (Firefox's widget) only calls the functions: it sees the
 * count as a plain word of the same size, and no C atomics header. */
#ifdef __cplusplus
typedef uint32_t clipboard_count;
extern "C" {
#else
#include <stdatomic.h>
typedef _Atomic uint32_t clipboard_count;
#endif

#define CLIPBOARD_DEVICE "/dev/area/core.servers.display.clipboard"
#define CLIPBOARD_BYTES (64u * 1024u)

struct clipboard_area {
    clipboard_count changes;  /* odd: being written */
    uint32_t length;          /* bytes of `text`, UTF-8, no terminator */
    uint32_t reserved[2];
    char text[CLIPBOARD_BYTES - 16u];
};

#define CLIPBOARD_TEXT_MAX ((uint32_t)sizeof(((struct clipboard_area *)0)->text))

/* The clipboard, mapped: NULL when this program may not have it, or the
 * desktop has none. Mapped once a process; nothing unmaps it. */
struct clipboard_area *clipboard_open(void);

/* Puts `length` bytes of UTF-8 text there; what does not fit is cut at a
 * character's boundary. A writer that died in the area is written over. */
void clipboard_put(struct clipboard_area *a, const char *text, uint32_t length);

/* Copies the text into `out` (at most `room` bytes, cut at a character's
 * boundary, not terminated) and says how many bytes that is; 0 when there is
 * none, or none could be read whole. `changes`, when not NULL, gets the
 * count the copy was read at: a program that keeps it knows whether what is
 * there now is what it saw, or wrote, last. */
uint32_t clipboard_take(const struct clipboard_area *a, char *out, uint32_t room, uint32_t *changes);

/* The count as it is now (even: at rest). */
uint32_t clipboard_changes(const struct clipboard_area *a);

#ifdef __cplusplus
}
#endif

#endif
