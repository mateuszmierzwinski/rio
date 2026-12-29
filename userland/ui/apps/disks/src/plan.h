/* plan — what erasing a volume or a disk, or applying a layout, comes to
 * as steps in order: volumes unmounted, a table written, filesystems made,
 * the new volume mounted (plan K10.7). Pure: the window runs the steps. */
#ifndef RIO_DISKS_PLAN_H
#define RIO_DISKS_PLAN_H

#include "disklist.h"

#define PLAN_STEPS 12u

enum plan_kind {
    PLAN_UNMOUNT, /* `text`: the mount point */
    PLAN_ASK,     /* `text`: a line for /proc/diskctl */
    PLAN_MOUNT,   /* `text`: the volume, `fstype` its kind, `at` where */
};

struct plan_step {
    enum plan_kind kind;
    char text[200];
    char fstype[8];
    char at[64];
};

struct plan {
    uint32_t count;
    struct plan_step step[PLAN_STEPS];
};

/* The toolbar's mount button as one step: a mounted volume comes off; one
 * that is not goes to /volumes/<its label, made fit for a path, or its name>,
 * the same place a format leaves it. False for no such volume. */
bool plan_mount_or_unmount(const struct disklist *l, uint32_t p, struct plan *out);

/* An empty filesystem on volume `p`, unmounted first when it is mounted and
 * mounted after. False (and an empty plan) for a volume the system stands on. */
bool plan_erase_volume(const struct disklist *l, uint32_t p, bool fat, const char *label, struct plan *out);

/* Disk `d` given a new table of the kind asked with one partition, and a
 * filesystem on that. Every mounted volume of the disk is unmounted first.
 * False for a disk with a volume the system stands on. */
bool plan_erase_disk(const struct disklist *l, uint32_t d, bool gpt, bool fat, const char *label, struct plan *out);

/* The layout `y` written, and a filesystem made on each slice that is not
 * kept. False when the steps do not fit. */
bool plan_layout(const struct disklist_layout *y, struct plan *out);

/* What a step is, for the person waiting: "Formatting sda1…". */
void plan_say(const struct plan_step *s, char *out, size_t room);

/* Where the kernel's list (/proc/disks) says volume `name` is mounted, into
 * `at` (of `room` bytes). False when the list has no such volume, it is not
 * mounted, or the place does not fit. */
bool plan_mounted_at(const char *proc_disks, const char *name, char *at, size_t room);

#endif
