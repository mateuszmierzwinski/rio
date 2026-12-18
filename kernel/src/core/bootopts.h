/* bootopts — kernel options kept in a file on the boot partition.
 *
 * **Why a file.** The VisionFive 2 boots this kernel with U-Boot's saved
 * `bootargs`, and on a board with no serial cable attached nobody can change
 * them. The FAT boot partition, though, is writable over SFTP from the
 * running system — so `/boot/cmdline.txt` is where an operator puts the
 * options for the next boot (`minikern.xfs_repair=check`, say).
 *
 * **The file is untrusted input**: anyone who can write the boot partition
 * can write it, and it is read before the root filesystem is mounted. So it
 * is accepted only in a narrow shape — one line of printable ASCII, at most
 * `BOOTOPTS_FILE_MAX` bytes — and any other shape is refused whole, never
 * half-taken. Within the line only `minikern.` options are taken (a
 * `console=` or `root=` there would change something this file is not for),
 * and an option whose key the command line already carries is ignored: the
 * firmware's `bootargs` win, and the first of two copies in the file wins,
 * which is also what `cmdline_value` would answer.
 *
 * Pure: no allocation, no console. What happened to each word is told to
 * the caller's `note` function, which is where the log lines are written. */
#ifndef MINIKERN_CORE_BOOTOPTS_H
#define MINIKERN_CORE_BOOTOPTS_H

#include <stddef.h>
#include <stdint.h>

#define BOOTOPTS_FILE_MAX 512u /* bytes of cmdline.txt accepted; a larger file is refused */
#define BOOTOPTS_KEY_MAX  64u  /* the longest key (`minikern.…` before `=`) taken */
#define BOOTOPTS_PREFIX   "minikern."

/* What became of one word of the file. */
enum bootopts_note {
    BOOTOPTS_TAKEN,     /* appended to the command line */
    BOOTOPTS_NOT_OURS,  /* not a `minikern.` option: ignored */
    BOOTOPTS_ALREADY,   /* its key is on the command line already: ignored */
    BOOTOPTS_MALFORMED, /* `minikern.` with no name, or a key past BOOTOPTS_KEY_MAX */
};

typedef void (*bootopts_note_fn)(void *self, enum bootopts_note what, const char *word,
                                 size_t len);

/* Writes `base` followed by the options of `file` (`len` bytes, not
 * NUL-terminated, possibly containing anything) to `out`, NUL-terminated.
 *
 * KERR_OK: `out` holds the merged line (`base` alone when nothing was
 * taken). Refused whole, `out` then holding `base` when it fits: KERR_FBIG
 * past `BOOTOPTS_FILE_MAX`; KERR_INVAL for a byte that is not printable
 * ASCII, space or tab (a NUL among them), or text after the first line;
 * KERR_NOSPC when `room` cannot hold `base`, a space and the whole line. */
int bootopts_merge(const char *base, const uint8_t *file, size_t len, char *out, size_t room,
                   bootopts_note_fn note, void *self);

#endif
