/* parttable — writing a disk's partition table (plan K10.7).
 *
 * `core/partition.h` reads a table; this makes one. Both kinds a disk is
 * given: the DOS table (four entries in sector 0) and the GPT (a header
 * and an entry array at each end of the disk, each sealed with a CRC, and
 * a protective DOS table in front so an old tool sees the disk as taken).
 *
 * A table is written whole, from a list of the partitions wanted: adding,
 * removing or resizing one is the same call with a different list. A
 * partition whose first sector does not move keeps its contents, because
 * nothing here writes inside a partition.
 *
 * Pure over a block device, and judged on the host by `sfdisk` and by
 * this kernel's own reader. */
#ifndef MINIKERN_CORE_PARTTABLE_H
#define MINIKERN_CORE_PARTTABLE_H

#include "core/blockdev.h"
#include "core/partition.h"

struct parttable {
    enum partition_table kind;
    uint32_t count;
    struct partition part[PARTITION_MAX]; /* ascending, `fat` choosing each one's type */
};

/* Random bytes a GPT needs: the disk's identity and one per partition. */
#define PARTTABLE_RANDOM_BYTES (16u * (PARTITION_MAX + 1u))

/* The first sector a partition may start at and the last it may end at.
 * Partitions start on a mebibyte, as every tool has made them since disks
 * stopped having cylinders. False when the disk is too small for a table. */
bool parttable_room(enum partition_table kind, const struct blockdev *dev, uint64_t *first,
                    uint64_t *last);

/* One partition over the whole disk: what a formatter makes of a disk
 * that has no table. KERR_INVAL when the disk is too small. */
int parttable_whole(enum partition_table kind, const struct blockdev *dev, bool fat,
                    struct parttable *out);

/* Whether `t` can be written to `dev`: a kind, at most PARTITION_MAX
 * partitions, each inside the room, ascending and apart. */
int parttable_check(const struct parttable *t, const struct blockdev *dev);

/* Writes `t`. A GPT's far copy goes first, so a write cut short leaves the
 * old table readable or the new one, never half of each at the front.
 * `random` is PARTTABLE_RANDOM_BYTES of entropy (unused for a DOS table
 * but for its four-byte disk signature). */
int parttable_write(const struct blockdev *dev, const struct parttable *t, const uint8_t *random);

/* Takes the table off: sector 0 and both GPT headers zeroed, so the disk
 * reads as having none. */
int parttable_clear(const struct blockdev *dev);

/* Records that the partition starting at `first` now holds FAT or not, in
 * whichever table the disk has: a formatter keeps the type telling the
 * truth. Changed in place, every other entry and identity left as it was.
 * KERR_NOENT when no partition starts there; KERR_NOSYS for a GPT of a
 * shape this file does not write. */
int parttable_set_fat(const struct blockdev *dev, uint64_t first, bool fat);

#endif
