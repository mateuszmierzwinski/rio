/* disk — the one block device the kernel has, and the cache over it.
 *
 * `core/bcache.h` is pure and host-tested; this is the live instance, over
 * whatever storage adapter the machine turned out to have — virtio today,
 * the SD host controller and NVMe next. Nothing above here knows which.
 */
#ifndef MINIKERN_KERNEL_DISK_H
#define MINIKERN_KERNEL_DISK_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

#include "core/bcache.h"
#include "core/blockdev.h"
#include "core/fdt.h"
#include "core/partition.h"
#include "core/volinfo.h"

/* Attaches the first storage device the machine offers and builds a cache
 * over it. KERR_NOENT when there is none, which is not an error: a kernel
 * that netboots has no disk and should say so once rather than fail. */
/* Which kind of device to attach, when a board has more than one.
 *
 * `NULL` or an empty string keeps the default order — NVMe, then SD, then
 * virtio — which is what a machine with one disk wants. A name restricts it
 * to that kind, which a machine with two needs: this board has a drive in
 * its M.2 slot *and* a card in its slot, and "the storage worth having" is
 * not always the one the operator means to boot from. */
void disk_prefer(const char *kind, uint32_t len);

/* Offers a filesystem image already in memory as the device, for
 * `minikern.disk=ram`. Called from the composition root before `disk_attach`,
 * with a range the frame allocator has been kept off. */
void disk_use_ram(phys_t at, uint64_t bytes);

int disk_attach(const struct fdt *fdt);

/* The cache, for a filesystem to read through. NULL when there is no disk. */
/* Every filesystem candidate the disk offers — each partition, or the whole
 * disk when it has no table — as a device of filesystem-sized blocks.
 *
 * Separate from `disk_cache`, which is the one the kernel boots from.
 * Automount walks these to find out what is actually on the machine. */
/* **Some of the numbers below this count may be empty**: a volume keeps
 * its number while it lives, so one dropped (its partition deleted, its
 * disk pulled out) leaves a gap. `disk_volume` and `disk_volume_info` are
 * NULL there. */
uint32_t disk_volume_count(void);

/* Which of the volumes above is the root filesystem: the XFS labelled
 * `ROOT`, or volume 0 when nothing is. `xfsmount` mounts it; automount
 * mounts the others. */
uint32_t disk_root_volume(void);

/* Whether the attached disk has a root filesystem: a volume labelled
 * `ROOT`, or an unlabelled XFS first volume. A card that is one FAT
 * partition has none; its volumes are still mounted, and `/` comes from the
 * command line. */
bool disk_has_root(void);
const struct blockdev *disk_volume(uint32_t i);

/* A disk that came after the boot's own (a USB drive): its partition table
 * is read and its volumes join the list after those there, named `base`
 * and the partition's number (`sda1`), or `base` alone for a disk with no
 * table. Listed and mountable by name, never mounted here. How many volumes
 * it gave, or a negative error: KERR_BUSY when there is no room for another
 * such disk (four at once), the read's error when its table could not be
 * read. */
int disk_add(const struct blockdev *dev, const char *base);

/* **The disks themselves**, for a tool that partitions and formats (plan
 * K10.7): the root's first, then every other the machine has, then one that
 * came after the boot. */
#define DISK_NONE 0xffffffffu

struct disk_facts {
    const char *name;            /* "nvme0n1", "sda" */
    const char *kind;            /* "nvme", "sd", "usb" */
    const struct blockdev *dev;  /* the disk whole, in its own sectors */
    enum partition_table table;
    bool late;                   /* came after the boot: may go again */
};

uint32_t disk_count(void);
bool disk_facts_of(uint32_t d, struct disk_facts *out);

/* The disk called `name`, or DISK_NONE. */
uint32_t disk_named(const char *name);

/* Where volume `vol` lies: on which disk, from which sector and how far,
 * and as a device of the disk's own sectors (what a formatter writes to;
 * `disk_volume` is the same volume in filesystem blocks). */
struct disk_place {
    uint32_t disk;
    bool whole; /* the disk itself, which has no table */
    uint64_t first, sectors;
    const struct blockdev *dev;
};

bool disk_volume_place(uint32_t vol, struct disk_place *out);

/* Reads volume `vol`'s first block again: after a format. */
void disk_reprobe(uint32_t vol);

/* **Reads disk `d`'s partition table again**, after it was rewritten.
 *
 * A volume whose partition is in the new table where it was keeps its
 * number, so one that is mounted goes on undisturbed; it is renamed when
 * its place in the table moved. Every other volume of the disk is dropped
 * and each new partition presented. KERR_BUSY, and nothing changed, when
 * `in_use` says a volume that would be dropped is mounted. */
int disk_reread(uint32_t d, bool (*in_use)(uint32_t vol));

/* Disk `d`, one `disk_add` brought, is gone: its volumes dropped and its
 * place free for the next. KERR_BUSY while `in_use` says one of them is
 * mounted, KERR_NOENT when `d` is no such disk. */
int disk_remove(uint32_t d, bool (*in_use)(uint32_t vol));

/* How many of the volumes are on the root's disk: they come first, and
 * they are the ones mounted at boot. The rest are other disks', presented
 * and probed but left unmounted until `mount(2)` asks. */
uint32_t disk_root_disk_count(void);

/* What volume `i` is (name, filesystem, label, identity, size); NULL past
 * the end. Read once at attach. */
const struct volinfo *disk_volume_info(uint32_t i);

/* The volume called `name` ("nvme0n1p1"), or disk_volume_count() for none. */
uint32_t disk_volume_named(const char *name);

struct bcache *disk_cache(void);

/* How many blocks the root disk's cache is to hold, before `disk_attach`
 * (0: the default; `minikern.blockcache`). */
void disk_set_cache_blocks(uint32_t blocks);

/* Gives a cache over a disk volume its run-writing buffer (bcache.h). */
void give_the_cache_a_gather_buffer(struct bcache *c, uint32_t block_size);

/* Makes `c` take `lock` around each operation (bcache.h): every disk below a
 * cache may wait for its interrupt with the kernel lock released. */
struct irqwait_device;
void lock_the_cache(struct bcache *c, struct irqwait_device *lock);

/* The device itself, for anything that wants whole sectors. */
const struct blockdev *disk_device(void);

bool disk_present(void);

/* Which adapter the device came from — "nvme", "virtio", or "" when there is
 * none. The boot log names it, because "a 64 MiB disk" is much less useful
 * than knowing which controller produced it. */
const char *disk_kind(void);

/* A self-test: writes a pattern to a sector near the end of the device,
 * reads it back through the cache, and restores what was there.
 *
 * It uses the **last** sector on purpose — a filesystem lives at the
 * beginning, and a test that scribbles on sector 0 destroys exactly the
 * thing the next test wants to read. It restores the original contents, and
 * reports whether the restore itself succeeded, because a test that leaves a
 * disk changed has broken the next one. */
int disk_selftest(void);

#endif
