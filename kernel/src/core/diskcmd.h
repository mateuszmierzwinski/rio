/* diskcmd — what a partitioning tool asks of the kernel, as a line of text
 * (plan K10.7), and the rule that keeps the system's own partitions safe.
 *
 *   table <disk> gpt|dos             one partition over the whole disk
 *   table <disk> gpt|dos <p> <p>...  the partitions named, each
 *                                    <first sector>+<sectors>:<x|f>
 *                                    (x: for XFS, f: for FAT)
 *   table <disk> none                the table taken off
 *   format <volume> xfs|vfat [label] an empty filesystem made
 *   eject <disk>                     its volumes unmounted and everything
 *                                    written: it may be pulled out
 *   check <volume>                   its filesystem scanned, nothing written
 *   repair <volume>                  scanned, and what is found put right
 *
 * A table is given whole. Adding, removing or resizing a partition is the
 * same line with a different list, and a partition named where it already
 * is keeps what it holds.
 *
 * Pure: the kernel's side (kernel/diskctl.h) finds the disk, checks what
 * is mounted and writes. */
#ifndef MINIKERN_CORE_DISKCMD_H
#define MINIKERN_CORE_DISKCMD_H

#include "core/parttable.h"

#define DISKCMD_NAME_MAX 16u  /* "mmcblk1p4" and a NUL, with room */
#define DISKCMD_LABEL_MAX 12u /* XFS keeps 12 characters, FAT 11 */

enum diskcmd_verb { DISKCMD_TABLE, DISKCMD_FORMAT, DISKCMD_EJECT, DISKCMD_CHECK, DISKCMD_REPAIR, DISKCMD_MOUNT };

struct diskcmd {
    enum diskcmd_verb verb;
    char target[DISKCMD_NAME_MAX];
    /* table: */
    struct parttable table; /* `count` 0 with a kind: one partition over the disk */
    /* format: */
    bool fat;
    char label[DISKCMD_LABEL_MAX + 1u];
};

/* Reads one command of `n` bytes (a trailing newline allowed). KERR_INVAL
 * for anything else: an unknown word, a name or label too long, a number
 * that is not one, more partitions than a table here holds. A label is
 * letters, digits, '-' and '_' ; FAT's is at most eleven. */
int diskcmd_parse(const char *text, uint32_t n, struct diskcmd *out);

/* Whether the table `t` leaves the partition at `first` of `sectors` as it
 * is: named there, with that length. The rule for a partition that may not
 * be lost (the root's, the boot's, one that is mounted). */
bool diskcmd_keeps(const struct parttable *t, uint64_t first, uint64_t sectors);

#endif
