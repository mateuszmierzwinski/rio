/* diskctl — the kernel's side of partitioning and formatting (plan K10.7).
 *
 * Two files. `/proc/disks` lists every disk and what is on it; a line
 * written to `/proc/diskctl` (root's) rewrites a disk's partition table or
 * makes an empty filesystem on a volume (`core/diskcmd.h` has the lines).
 *
 * **What the system stands on is refused here, not in the tool**: the
 * root's volume and the boot's may not be formatted, and a new table must
 * name each of them, and every mounted volume, exactly where it is. A tool
 * with a bug, or a line typed by hand, meets the same refusal.
 *
 *   /proc/disks
 *     disk <name> <kind> <bytes> <sector bytes> <gpt|dos|none> <system|removable|fixed> <model...>
 *     part <name> <disk> <first sector> <sectors> <xfs|vfat|unknown> <flags> <mount point|-> <label...|->
 *   flags: `-`, or of `mounted`, `ro`, `root`, `boot`, `protected`, comma-separated.
 *   A disk with no table has one `part` line, the disk whole, named as the disk.
 *
 *   /proc/diskctl (read)
 *     state idle|busy
 *     last <the last line written> -> <0 or a negative error>
 */
#ifndef KERNEL_DISKCTL_H
#define KERNEL_DISKCTL_H

#include <stdbool.h>
#include <stdint.h>

/* Whether volume `vol` is one the system stands on: the root's, or the
 * boot's (mounted at /boot, or labelled BOOT on the root's disk). */
bool diskctl_protected(uint32_t vol);

/* `/proc/disks`. */
uint32_t diskctl_disks_text(char *out, uint32_t room);

/* `/proc/diskctl`, read and written. A write returns when the work is
 * done: 0, or KERR_PERM for what is protected, KERR_BUSY for what is
 * mounted (or while another command runs), KERR_NOENT for no such disk or
 * volume, KERR_INVAL for a line that is not a command or a table that does
 * not fit, KERR_NOTSUP for a disk with more partitions than are kept here. */
uint32_t diskctl_state_text(char *out, uint32_t room);
int32_t diskctl_written(const char *text, uint32_t n);

/* A disk that could go has gone. `was_in_use`: a volume of it was mounted,
 * so what was not yet written is lost; counted and named in
 * /proc/diskctl (`pulled-in-use <count> <model>`) for the desktop to say. */
void diskctl_disk_went(const char *name, bool was_in_use, const char *model);

/* Every volume of disk `disk` that holds a filesystem known here, mounted
 * under /volumes by its label (or its name): what a stick plugged in gets
 * (Matt, 2026-12-29: "Automount - yes. In volumes."). */
void diskctl_automount(const char *disk);

/* Who knows a disk's model by its kind ("nvme", "usb"): the composition
 * root, which has the drivers. */
void diskctl_set_model_of(const char *(*model_of)(const char *kind, const char *name));

/* Who writes everything programs have written to the filesystems (the
 * kernel's sync), called before a disk is ejected. */
void diskctl_set_sync(int (*sync)(void));

/* Who checks and who repairs the XFS volume a path is on (the mount layer's
 * xfsmount_check and xfsmount_repair): `check <volume>` and `repair
 * <volume>` use them, and report through /proc/diskctl's `progress
 * <thousandths> <what>` and `report <what was found>` lines. */
struct xfs_repair_report;
void diskctl_set_xfs(int (*check)(const char *path, struct xfs_repair_report *r),
                     int (*repair)(const char *path, struct xfs_repair_report *r));

#endif
