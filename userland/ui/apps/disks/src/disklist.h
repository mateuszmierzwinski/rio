/* disklist — the disks as the kernel lists them (/proc/disks), and a
 * partition layout being edited before it is asked for (plan K10.7).
 *
 * Pure: text in, a model out; an edit on the model, the command line for
 * /proc/diskctl out. The window (disks_main.c) reads the file, draws the
 * model and writes the command. The kernel refuses what must not be done
 * whatever this says (kernel/src/kernel/diskctl.h); what is here only keeps
 * the tool from offering it. */
#ifndef RIO_DISKS_DISKLIST_H
#define RIO_DISKS_DISKLIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DISKLIST_DISKS 6u
#define DISKLIST_PARTS 24u
#define DISKLIST_TABLE 4u /* partitions a table here holds (the kernel's PARTITION_MAX) */
#define DISKLIST_NAME 16u

struct disklist_disk {
    char name[DISKLIST_NAME];
    char kind[8];   /* "nvme", "sd", "usb" */
    char table[8];  /* "gpt", "dos", "none" */
    char role[12];  /* "system", "removable", "fixed" */
    char model[48]; /* "" when the kernel knows none */
    uint64_t bytes;
    uint32_t sector;
};

struct disklist_part {
    char name[DISKLIST_NAME];
    char disk[DISKLIST_NAME];
    char fstype[8]; /* "xfs", "vfat", "unknown" */
    char mount[64]; /* "" when not mounted */
    char label[24]; /* "" for none */
    uint64_t first, sectors;
    bool mounted, readonly, root, boot, guarded; /* guarded: the system stands on it */
};

struct disklist {
    uint32_t disks, parts;
    struct disklist_disk disk[DISKLIST_DISKS];
    struct disklist_part part[DISKLIST_PARTS];
};

/* Reads /proc/disks. Lines it does not know are passed over; more disks or
 * partitions than fit are left out. */
void disklist_parse(const char *text, struct disklist *out);

/* The partitions of disk `d` in the order they lie, as indices into
 * `part`; how many. A disk without a table has one: itself, whole. */
uint32_t disklist_parts_of(const struct disklist *l, uint32_t d, uint32_t out[DISKLIST_TABLE]);

/* Whether `p` is a disk whole rather than a partition of one. */
bool disklist_is_whole(const struct disklist *l, uint32_t p);

/* "29.5 GiB", "512 MiB": three figures, binary units. */
void disklist_size(uint64_t bytes, char *out, size_t room);

/* ── a layout being edited ─────────────────────────────────────────────── */

struct disklist_slice {
    uint64_t first, sectors;
    bool fat;                 /* what a new one is to hold */
    bool kept;                /* there already, untouched: keeps what it holds */
    bool locked;              /* guarded or mounted: may not go or change */
    char name[DISKLIST_NAME]; /* a kept one's name; "" for a new one */
    char label[24];
};

struct disklist_layout {
    char disk[DISKLIST_NAME];
    bool gpt, table_fixed;    /* table_fixed: a locked slice is in it, so its kind stays */
    uint32_t sector;
    uint64_t from, until;     /* where partitions may lie: [from, until) in sectors */
    uint64_t disk_sectors;
    uint32_t count;
    struct disklist_slice slice[DISKLIST_TABLE];
};

/* The layout disk `d` has now, every partition kept. A disk without a
 * table starts empty, as a GPT. */
void disklist_layout_of(const struct disklist *l, uint32_t d, struct disklist_layout *out);

/* The table's kind changed (false when it is fixed): the room partitions
 * may lie in changes with it, and none of them is kept, since a table of
 * another kind is a new table. */
bool disklist_layout_kind(struct disklist_layout *y, bool gpt);

/* The largest gap between the slices, in sectors, and where it starts. */
uint64_t disklist_layout_gap(const struct disklist_layout *y, uint64_t *first);

/* A new slice over the largest gap. False when there is no gap of at
 * least a mebibyte, or the table is full. */
bool disklist_layout_add(struct disklist_layout *y, bool fat);

/* Slice `i` cut in two halves, the second new. False when it is locked,
 * too small to halve, or the table is full. */
bool disklist_layout_split(struct disklist_layout *y, uint32_t i);

/* Slice `i` taken out. False when it is locked. */
bool disklist_layout_remove(struct disklist_layout *y, uint32_t i);

/* Slice `i`'s end moved by `mib` mebibytes (negative: shorter), as far as
 * the next slice or the room's end allows and never below 4 MiB. False
 * when it is locked or nothing moved. It is no longer kept. */
bool disklist_layout_resize(struct disklist_layout *y, uint32_t i, int64_t mib);

/* Whether the layout differs from what the disk has: something to apply. */
bool disklist_layout_changed(const struct disklist *l, uint32_t d, const struct disklist_layout *y);

/* The line for /proc/diskctl that asks for this layout. The length, or 0
 * when it does not fit. */
size_t disklist_table_line(const struct disklist_layout *y, char *out, size_t room);

/* The line that makes a filesystem: "format <volume> xfs|vfat [label]". */
size_t disklist_format_line(const char *volume, bool fat, const char *label, char *out, size_t room);

/* The name slice `i` will have once the table is written ("sda2"). */
void disklist_slice_name(const struct disklist_layout *y, uint32_t i, char out[DISKLIST_NAME + 4u]);

/* A label made fit for a filesystem: letters, digits, '-' and '_' kept,
 * anything else dropped, cut to 11 (FAT) or 12 (XFS). */
void disklist_label(const char *typed, bool fat, char *out, size_t room);

#endif
