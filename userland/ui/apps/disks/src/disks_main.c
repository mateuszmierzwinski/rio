/* rio-disks — the disk tool (plan K10.7): every disk and what is on it at
 * the left, the one picked out at the right, and three things to do with
 * it: erase (a new filesystem, on a disk a new table first), partition (a
 * layout edited on a pie and applied) and mount or unmount.
 *
 * `rio-disks -format <disk or volume>` is the formatter alone: the erase
 * sheet as a small window, which is what the desktop opens for a disk
 * nothing can be read from.
 *
 * It asks; the kernel decides (/proc/diskctl). What the system stands on is
 * shown locked here and refused there. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "disklist.h"
#include "effects.h"
#include "look.h"
#include "plan.h"
#include "ui.h"
#include "ui_popup.h"
#include "defrag_run.h"
#include "widgets.h"

#define START_W 880
#define START_H 560
#define DIALOG_W 460
#define DIALOG_H 330
#define NOTE_H 250 /* the two small windows about a removal */
#define WIDTH (s.win.canvas.width)
#define HEIGHT (s.win.canvas.height)
#define BAR_H 54   /* the toolbar */
#define SIDE_W 236 /* the sidebar */
#define ROW_H 30
#define HEAD_H 26
#define PAD 22
#define ROWS (DISKLIST_DISKS + DISKLIST_PARTS + 2u)
#define KEY_BACKSPACE 0xff08u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu

enum sheet { SHEET_NONE, SHEET_ERASE, SHEET_PARTITION, SHEET_CONFIRM, SHEET_BUSY, SHEET_SAID, SHEET_SCAN, SHEET_DEFRAG };
enum row_kind { ROW_HEAD, ROW_DISK, ROW_PART };
enum act { ACT_MOUNT = 1, ACT_SCAN, ACT_DEFRAG, ACT_PARTITION, ACT_ERASE, ACT_EJECT }; /* what a row of the right-click menu does */
#define MENU_MAX 6u

struct row {
    enum row_kind kind;
    uint32_t index;    /* the disk or the partition; for a head, 1 for "External" */
    int32_t y;
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    uint32_t buttons;
    bool dialog;                 /* the formatter alone */
    char text[4096];             /* /proc/disks as last read */
    struct disklist list;
    struct row row[ROWS];
    uint32_t rows;
    char chosen[DISKLIST_NAME];  /* the disk or volume picked out, by name */
    bool chosen_disk;
    enum sheet sheet;
    struct {                     /* the erase sheet */
        bool fat, gpt;
        char label[16];
    } erase;
    struct disklist_layout lay;  /* the partition sheet */
    uint32_t slice;              /* the slice picked out, or one past them for none */
    struct plan plan;            /* what is running, or about to */
    pthread_t worker;
    volatile uint32_t step;
    volatile int failed;         /* the errno a step ended with, 0 while all is well */
    volatile bool finished;
    char said[240];              /* what the last work came to; a '\n' starts a new line */
    bool said_bad;
    const char *said_title;      /* over it, when it is not "Done" or "It did not work" */
    bool scan_repairs;           /* the scan sheet: repair what is found, or only look */
    bool scanning;               /* the work that runs is a scan: its own picture, and a report at its end */
    uint32_t scan_permille;      /* how far the kernel says it is */
    char scan_what[64];          /* and what it says it is doing */
    struct defrag_job seen;      /* the defragmenter's numbers and map, as last looked at */
    struct ui_popup popup;       /* the right-click menu over the sidebar */
    struct ui_popup_item popup_item[MENU_MAX];
} s;

/* ── reading ───────────────────────────────────────────────────────────── */

static bool read_text(const char *path, char *to, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, to, room - 1) : -1;
    if (fd >= 0) {
        close(fd);
    }
    to[n > 0 ? n : 0] = '\0';
    return n > 0;
}

static uint32_t disk_named(const char *name) {
    uint32_t d = 0;
    while (d < s.list.disks && strcmp(s.list.disk[d].name, name) != 0) {
        d++;
    }
    return d;
}

static uint32_t part_named(const char *name) {
    uint32_t p = 0;
    while (p < s.list.parts && strcmp(s.list.part[p].name, name) != 0) {
        p++;
    }
    return p;
}

/* The disk picked out, or the one the volume picked out is on; `disks` for none. */
static uint32_t chosen_disk(void) {
    uint32_t p = part_named(s.chosen);
    if (s.chosen_disk || p == s.list.parts) {
        return disk_named(s.chosen);
    }
    return disk_named(s.list.part[p].disk);
}

/* The volume picked out; `parts` when a disk is, or nothing. */
static uint32_t chosen_part(void) {
    return s.chosen_disk ? s.list.parts : part_named(s.chosen);
}

/* A disk that may come and go: plugged in, or ejected and still in its port. */
static bool external(uint32_t d) {
    return strcmp(s.list.disk[d].role, "removable") == 0 || strcmp(s.list.disk[d].role, "ejected") == 0;
}

/* The sidebar's rows: the fixed disks under "Internal", the others under
 * "External", each disk followed by its volumes as they lie. */
static void lay_the_rows(void) {
    int32_t y = UI_CONTENT_TOP + BAR_H + 8;
    s.rows = 0;
    for (uint32_t side = 0; side < 2; side++) {
        bool any = false;
        for (uint32_t d = 0; d < s.list.disks; d++) {
            uint32_t parts[DISKLIST_TABLE], n = disklist_parts_of(&s.list, d, parts);
            if (external(d) != (side == 1)) {
                continue;
            }
            if (!any) {
                s.row[s.rows++] = (struct row){ROW_HEAD, side, y};
                y += HEAD_H;
                any = true;
            }
            s.row[s.rows++] = (struct row){ROW_DISK, d, y};
            y += ROW_H;
            for (uint32_t i = 0; i < n && !disklist_is_whole(&s.list, parts[i]); i++) {
                s.row[s.rows++] = (struct row){ROW_PART, parts[i], y};
                y += ROW_H;
            }
        }
    }
}

/* Reads the list again; true when it changed. What was picked out stays
 * picked out by its name, or the first disk is when it has gone. */
static bool read_the_disks(void) {
    static char now[sizeof s.text];
    if (!read_text("/proc/disks", now, sizeof now) || strcmp(now, s.text) == 0) {
        return false;
    }
    memcpy(s.text, now, sizeof s.text);
    disklist_parse(s.text, &s.list);
    if (disk_named(s.chosen) == s.list.disks && part_named(s.chosen) == s.list.parts && s.list.disks != 0) {
        snprintf(s.chosen, sizeof s.chosen, "%s", s.list.disk[0].name);
        s.chosen_disk = true;
    }
    lay_the_rows();
    return true;
}

/* ── places ────────────────────────────────────────────────────────────── */

static struct widgets pen(void) {
    return (struct widgets){&s.win.canvas, &s.font};
}

/* The toolbar's buttons from the right: 0 mount, 1 erase, 2 partition. */
static struct canvas_rect tool(uint32_t i) {
    return (struct canvas_rect){WIDTH - PAD - 104 - (int32_t)i * 114, UI_CONTENT_TOP + 11, 104, 32};
}

static struct canvas_rect detail(void) {
    return (struct canvas_rect){SIDE_W, UI_CONTENT_TOP + BAR_H, WIDTH - SIDE_W, HEIGHT - UI_CONTENT_TOP - BAR_H};
}

/* The sheet's card: the whole window for the formatter alone, else centred. */
static struct canvas_rect card(int32_t w, int32_t h) {
    if (s.dialog) {
        return (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    }
    return (struct canvas_rect){(WIDTH - w) / 2, UI_CONTENT_TOP + (HEIGHT - UI_CONTENT_TOP - h) / 2, w, h};
}

static struct canvas_rect erase_card(void) {
    return card(460, 306);
}

static struct canvas_rect partition_card(void) {
    return card(640, 400);
}

static struct canvas_rect small_card(void) {
    return card(440, 190);
}

/* A sheet's two buttons at its foot: 0 the one that does it, 1 cancel. */
static struct canvas_rect foot(struct canvas_rect c, uint32_t i) {
    return (struct canvas_rect){c.x + c.w - PAD - 110 - (int32_t)i * 122, c.y + c.h - 50, 110, 32};
}

/* A sheet's line `i` of a name and a control: the control's place. */
static struct canvas_rect control(struct canvas_rect c, uint32_t i) {
    return (struct canvas_rect){c.x + 150, c.y + 112 + (int32_t)i * 44, c.w - 150 - PAD, 32};
}

/* ── what is picked out, in words ──────────────────────────────────────── */

static const char *table_name(const char *table) {
    if (strcmp(table, "gpt") == 0) {
        return "GUID Partition Map";
    }
    return strcmp(table, "dos") == 0 ? "Master Boot Record" : "No partition table";
}

static const char *kind_name(const char *kind) {
    if (strcmp(kind, "usb") == 0) {
        return "USB";
    }
    return strcmp(kind, "nvme") == 0 ? "NVMe" : (strncmp(kind, "sd", 2) == 0 ? "SD card" : kind);
}

static const char *format_name(const char *fstype) {
    if (strcmp(fstype, "xfs") == 0) {
        return "XFS";
    }
    return strcmp(fstype, "vfat") == 0 ? "FAT" : "Not formatted";
}

static const char *disk_title(uint32_t d) {
    return s.list.disk[d].model[0] != '\0' ? s.list.disk[d].model : s.list.disk[d].name;
}

static const char *part_title(uint32_t p) {
    return s.list.part[p].label[0] != '\0' ? s.list.part[p].label : s.list.part[p].name;
}

/* The name of what a sheet is about. */
static const char *chosen_title(void) {
    uint32_t p = chosen_part(), d = chosen_disk();
    if (p < s.list.parts) {
        return part_title(p);
    }
    return d < s.list.disks ? disk_title(d) : s.chosen;
}

/* Whether the picked-out thing may be erased: not what the system stands on. */
static bool may_erase(void) {
    uint32_t p = chosen_part(), d = chosen_disk();
    if (p < s.list.parts) {
        return !s.list.part[p].guarded;
    }
    return d < s.list.disks && strcmp(s.list.disk[d].role, "system") != 0;
}

/* Whether the picked-out volume can be mounted or unmounted, and which. */
static bool may_mount(bool *unmount) {
    uint32_t p = chosen_part();
    if (p == s.list.parts || s.list.part[p].guarded) {
        return false;
    }
    *unmount = s.list.part[p].mounted;
    return s.list.part[p].mounted || strcmp(s.list.part[p].fstype, "unknown") != 0;
}

static const char *reason(int failed);
static void open_defrag(void);

/* The defragmenter's job: one, the window's. */
static struct defrag_job job = {.lock = PTHREAD_MUTEX_INITIALIZER};

/* Whether the picked-out volume can be defragmented: XFS, mounted (its files
 * are rewritten through it), and not one the system runs from (a program
 * that has a file open would keep the old copy). */
static bool may_defrag(void) {
    uint32_t p = chosen_part();
    return p < s.list.parts && strcmp(s.list.part[p].fstype, "xfs") == 0 && s.list.part[p].mounted && !s.list.part[p].guarded;
}

/* Whether the picked-out thing is a volume whose filesystem can be scanned. */
static bool may_scan(void) {
    uint32_t p = chosen_part();
    return p < s.list.parts && strcmp(s.list.part[p].fstype, "unknown") != 0;
}

static uint64_t chosen_bytes(void) {
    uint32_t p = chosen_part(), d = chosen_disk();
    if (p < s.list.parts) {
        return s.list.part[p].sectors * (d < s.list.disks ? s.list.disk[d].sector : 512u);
    }
    return d < s.list.disks ? s.list.disk[d].bytes : 0;
}

/* ── drawing: the window ───────────────────────────────────────────────── */

static void draw_toolbar(void) {
    struct widgets w = pen();
    bool unmount = false, mount = may_mount(&unmount);
    canvas_fill(w.canvas, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, BAR_H}, widgets_side());
    widgets_text(&w, PAD, UI_CONTENT_TOP + 34, 19.0f, "Disk Utility", look_ink());
    widgets_button(&w, tool(3), "First Aid", false, may_scan());
    widgets_button(&w, tool(2), "Partition", false, chosen_disk() < s.list.disks);
    widgets_button(&w, tool(1), "Erase", false, may_erase());
    widgets_button(&w, tool(0), unmount ? "Unmount" : "Mount", false, mount);
}

static void draw_row(const struct row *r) {
    struct widgets w = pen();
    bool disk = r->kind == ROW_DISK;
    const char *name = disk ? s.list.disk[r->index].name : s.list.part[r->index].name;
    const char *title = disk ? disk_title(r->index) : part_title(r->index);
    bool picked = strcmp(name, s.chosen) == 0 && disk == s.chosen_disk;
    int32_t x = disk ? 14 : 34;
    struct canvas_rect mark = {x, r->y + 5, 20, 20};
    if (picked) {
        canvas_round_rect(w.canvas, (struct canvas_rect){8, r->y, SIDE_W - 16, ROW_H - 2}, 7, widgets_accent());
    }
    widgets_drive(&w, mark, disk && external(r->index), picked ? 0xffffffffu : look_grey());
    widgets_text(&w, x + 28, r->y + 19, 14.0f, title, picked ? 0xffffffffu : look_ink());
}

static void draw_sidebar(void) {
    struct widgets w = pen();
    canvas_fill(w.canvas, (struct canvas_rect){0, UI_CONTENT_TOP + BAR_H, SIDE_W, HEIGHT - UI_CONTENT_TOP - BAR_H},
                widgets_side());
    for (uint32_t i = 0; i < s.rows; i++) {
        if (s.row[i].kind == ROW_HEAD) {
            widgets_text(&w, 16, s.row[i].y + 18, 12.0f, s.row[i].index == 1 ? "External" : "Internal", look_grey());
        } else {
            draw_row(&s.row[i]);
        }
    }
}

/* The head of the detail: a drive, the name, a line under it, the size in a box at the right. */
static void draw_title(struct canvas_rect r, const char *name, const char *under, bool removable) {
    struct widgets w = pen();
    struct canvas_rect tile = {r.x + PAD, r.y + PAD, 56, 56}, box = {r.x + r.w - PAD - 150, r.y + PAD + 4, 150, 48};
    char size[24];
    canvas_round_rect(w.canvas, tile, 12, look_field(235));
    widgets_drive(&w, (struct canvas_rect){tile.x + 8, tile.y + 8, 40, 40}, removable, widgets_accent());
    widgets_text(&w, tile.x + 72, tile.y + 26, 21.0f, name, look_ink());
    widgets_text(&w, tile.x + 72, tile.y + 48, 13.0f, under, look_grey());
    disklist_size(chosen_bytes(), size, sizeof size);
    canvas_round_rect(w.canvas, box, 9, look_field(235));
    widgets_text_centred(&w, box, 19.0f, size, look_ink());
}

/* One line of the legend under the bar: a dot, a name, a size. */
static void legend(int32_t x, int32_t y, canvas_color colour, const char *name, uint64_t bytes) {
    struct widgets w = pen();
    char size[24];
    disklist_size(bytes, size, sizeof size);
    canvas_round_rect(w.canvas, (struct canvas_rect){x, y - 10, 10, 10}, 5, colour);
    widgets_text(&w, x + 16, y, 13.0f, name, look_ink());
    widgets_text(&w, x + 16, y + 17, 12.0f, size, look_grey());
}

/* A disk's partitions and the space none has, as a bar with its legend. */
static void draw_disk_bar(struct canvas_rect r, uint32_t d) {
    struct widgets w = pen();
    struct widgets_part part[WIDGETS_PARTS];
    uint32_t parts[DISKLIST_TABLE], n = disklist_parts_of(&s.list, d, parts), count = 0;
    uint64_t at = 0, sector = s.list.disk[d].sector, end = s.list.disk[d].bytes / sector;
    int32_t x = r.x;
    for (uint32_t i = 0; i < n; i++) {
        const struct disklist_part *p = &s.list.part[parts[i]];
        if (p->first > at) {
            part[count++] = (struct widgets_part){p->first - at, widgets_free(), false};
        }
        bool blank = disklist_is_whole(&s.list, parts[i]) && strcmp(p->fstype, "unknown") == 0;
        canvas_color colour = blank ? widgets_free() : widgets_colour(i);
        part[count++] = (struct widgets_part){p->sectors, colour, false};
        legend(x, r.y + r.h + 28, colour, blank ? "Not formatted" : part_title(parts[i]), p->sectors * sector);
        x += (r.w - 10) / (int32_t)DISKLIST_TABLE;
        at = p->first + p->sectors;
    }
    if (end > at) {
        part[count++] = (struct widgets_part){end - at, widgets_free(), false};
    }
    widgets_bar(&w, r, part, count);
}

/* A mounted volume's used and free space as a bar; an unmounted one's is not known. */
static void draw_volume_bar(struct canvas_rect r, uint32_t p, uint64_t *used, uint64_t *avail) {
    struct widgets w = pen();
    struct statvfs v;
    struct widgets_part part[2] = {{0, widgets_accent(), false}, {1, widgets_free(), false}};
    *used = *avail = 0;
    if (s.list.part[p].mounted && statvfs(s.list.part[p].mount, &v) == 0 && v.f_blocks != 0) {
        *avail = (uint64_t)v.f_bavail * v.f_frsize;
        *used = (uint64_t)(v.f_blocks - v.f_bfree) * v.f_frsize;
        part[0].weight = *used;
        part[1].weight = *avail;
        legend(r.x, r.y + r.h + 28, widgets_accent(), "Used", *used);
        legend(r.x + 170, r.y + r.h + 28, widgets_free(), "Free", *avail);
    }
    widgets_bar(&w, r, part, 2);
}

/* The table of facts: two columns of name and value on a card, `n` of them. */
static void draw_facts(struct canvas_rect r, const char *const name[], char value[][64], uint32_t n) {
    struct widgets w = pen();
    int32_t half = r.w / 2;
    canvas_round_rect(w.canvas, r, 10, widgets_card());
    for (uint32_t i = 0; i < n; i++) {
        int32_t x = r.x + (int32_t)(i % 2u) * half, y = r.y + 12 + (int32_t)(i / 2u) * 34;
        widgets_text(&w, x + 16, y + 16, 13.0f, name[i], look_grey());
        widgets_text_right(&w, x + half - 16, y + 16, 13.0f, value[i], look_ink());
        if (i % 2u == 0 && i + 2u < n) {
            canvas_fill_over(w.canvas, (struct canvas_rect){r.x + 12, y + 28, r.w - 24, 1}, canvas_rgba(120, 135, 150, 60));
        }
    }
}

static void draw_disk(struct canvas_rect r, uint32_t d) {
    static const char *const name[] = {"Location", "Connection", "Partition map", "Capacity", "Device", "Volumes"};
    const struct disklist_disk *k = &s.list.disk[d];
    uint32_t parts[DISKLIST_TABLE];
    char value[6][64], under[96];
    snprintf(under, sizeof under, "%s %s disk  •  %s", kind_name(k->kind), external(d) ? "external" : "internal",
             table_name(k->table));
    draw_title(r, disk_title(d), under, external(d));
    draw_disk_bar((struct canvas_rect){r.x + PAD, r.y + 108, r.w - 2 * PAD, 34}, d);
    snprintf(value[0], sizeof value[0], "%s", external(d) ? "External" : "Internal");
    snprintf(value[1], sizeof value[1], "%s", kind_name(k->kind));
    snprintf(value[2], sizeof value[2], "%s", table_name(k->table));
    disklist_size(k->bytes, value[3], sizeof value[3]);
    snprintf(value[4], sizeof value[4], "%s", k->name);
    snprintf(value[5], sizeof value[5], "%u%s", disklist_parts_of(&s.list, d, parts),
             strcmp(k->role, "system") == 0 ? " (the system's)" : "");
    draw_facts((struct canvas_rect){r.x + PAD, r.y + 212, r.w - 2 * PAD, 118}, name, value, 6);
}

static void draw_volume(struct canvas_rect r, uint32_t p) {
    static const char *const name[] = {"Mount point", "Type", "Capacity", "Available", "Used", "Device"};
    const struct disklist_part *k = &s.list.part[p];
    char value[6][64], under[96];
    uint64_t used = 0, avail = 0;
    snprintf(under, sizeof under, "%s volume  •  %s%s", format_name(k->fstype), k->name,
             k->guarded ? "  •  protected: the system runs from it" : "");
    draw_title(r, part_title(p), under, false);
    draw_volume_bar((struct canvas_rect){r.x + PAD, r.y + 108, r.w - 2 * PAD, 34}, p, &used, &avail);
    snprintf(value[0], sizeof value[0], "%s", k->mounted ? k->mount : "Not mounted");
    snprintf(value[1], sizeof value[1], "%s%s", format_name(k->fstype), k->readonly ? " (read-only)" : "");
    disklist_size(chosen_bytes(), value[2], sizeof value[2]);
    disklist_size(avail, value[3], sizeof value[3]);
    disklist_size(used, value[4], sizeof value[4]);
    snprintf(value[5], sizeof value[5], "%s", k->name);
    if (!k->mounted) {
        snprintf(value[3], sizeof value[3], "—");
        snprintf(value[4], sizeof value[4], "—");
    }
    draw_facts((struct canvas_rect){r.x + PAD, r.y + 212, r.w - 2 * PAD, 118}, name, value, 6);
}

static void draw_detail(void) {
    struct widgets w = pen();
    struct canvas_rect r = detail();
    uint32_t p = chosen_part(), d = chosen_disk();
    canvas_fill(w.canvas, r, look_glass(150));
    if (p < s.list.parts) {
        draw_volume(r, p);
    } else if (d < s.list.disks) {
        draw_disk(r, d);
    } else {
        widgets_text_centred(&w, r, 16.0f, "No disks", look_grey());
    }
}

/* ── drawing: the sheets ───────────────────────────────────────────────── */

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* A sheet's card over the dimmed window, with its title. */
static void draw_card(struct canvas_rect c, const char *title) {
    struct widgets w = pen();
    if (!s.dialog) {
        canvas_fill_over(w.canvas, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP},
                         canvas_rgba(0, 0, 0, 90));
    }
    canvas_round_rect(w.canvas, c, s.dialog ? 0 : 14, widgets_card());
    widgets_text(&w, c.x + PAD, c.y + 38, 18.0f, title, look_ink());
}

/* The least a filesystem of each kind takes (the kernel's makers'). */
static bool xfs_fits(void) {
    return chosen_bytes() >= 300ull * 1048576ull;
}

static bool fat_fits(void) {
    return chosen_bytes() >= 4ull * 1048576ull;
}

static void draw_erase(void) {
    struct widgets w = pen();
    struct canvas_rect c = erase_card();
    char title[96], size[24], about[96];
    bool disk = chosen_part() == s.list.parts;
    snprintf(title, sizeof title, s.dialog ? "Format “%s”" : "Erase “%s”?", chosen_title());
    draw_card(c, title);
    disklist_size(chosen_bytes(), size, sizeof size);
    snprintf(about, sizeof about, "Capacity %s  •  %s", size, s.chosen);
    widgets_text(&w, c.x + PAD, c.y + 64, 13.0f, about, look_ink());
    widgets_text(&w, c.x + PAD, c.y + 84, 13.0f, "Everything on it is erased and cannot be brought back.", look_grey());
    widgets_text(&w, c.x + PAD, control(c, 0).y + 21, 14.0f, "Name", look_ink());
    widgets_field(&w, control(c, 0), s.erase.label, true);
    widgets_text(&w, c.x + PAD, control(c, 1).y + 21, 14.0f, "Format", look_ink());
    widgets_pair(&w, control(c, 1), "XFS", "FAT", s.erase.fat, xfs_fits());
    if (disk) {
        widgets_text(&w, c.x + PAD, control(c, 2).y + 21, 14.0f, "Partition table", look_ink());
        widgets_pair(&w, control(c, 2), "GPT", "DOS (MBR)", !s.erase.gpt, true);
    }
    widgets_button(&w, foot(c, 0), s.dialog ? "Start" : "Erase", true, fat_fits());
    widgets_button(&w, foot(c, 1), s.dialog ? "Close" : "Cancel", false, true);
}

/* The layout as a pie's parts: its slices and the gaps between and after
 * them. `slice_of[i]` is the slice part i shows, or the count for a gap. */
static uint32_t pie_parts(struct widgets_part part[WIDGETS_PARTS], uint32_t slice_of[WIDGETS_PARTS]) {
    uint64_t at = s.lay.from;
    uint32_t n = 0;
    for (uint32_t i = 0; i <= s.lay.count; i++) {
        uint64_t next = i < s.lay.count ? s.lay.slice[i].first : s.lay.until;
        if (next > at + 2048u) {
            slice_of[n] = s.lay.count;
            part[n++] = (struct widgets_part){next - at, widgets_free(), false};
        }
        if (i < s.lay.count) {
            slice_of[n] = i;
            part[n++] = (struct widgets_part){s.lay.slice[i].sectors, widgets_colour(i), i == s.slice};
            at = s.lay.slice[i].first + s.lay.slice[i].sectors;
        }
    }
    return n;
}

static struct canvas_rect pie_rect(struct canvas_rect c) {
    return (struct canvas_rect){c.x + PAD, c.y + 58, 224, 224};
}

/* Under the pie: 0 "+", 1 "−", then the table's kind. */
static struct canvas_rect pie_button(struct canvas_rect c, uint32_t i) {
    return (struct canvas_rect){c.x + PAD + (int32_t)i * 44, c.y + 296, 38, 30};
}

static struct canvas_rect kind_pair(struct canvas_rect c) {
    return (struct canvas_rect){c.x + PAD + 96, c.y + 296, 128, 30};
}

/* Right of the pie, line `i`: the control's place. */
static struct canvas_rect slice_control(struct canvas_rect c, uint32_t i) {
    return (struct canvas_rect){c.x + 370, c.y + 100 + (int32_t)i * 44, c.w - 370 - PAD, 32};
}

/* The size line's two steppers: 0 "−", 1 "+". */
static struct canvas_rect stepper(struct canvas_rect c, uint32_t i) {
    struct canvas_rect line = slice_control(c, 2);
    return (struct canvas_rect){line.x + line.w - 76 + (int32_t)i * 40, line.y, 36, 32};
}

static const char *slice_note(const struct disklist_slice *k) {
    if (k->locked) {
        return "Locked: it is in use.";
    }
    return k->kept ? "Keeps what it holds." : "Will be erased and formatted.";
}

/* The picked-out slice's name, format and size, each with its control. */
static void draw_slice(struct canvas_rect c) {
    struct widgets w = pen();
    struct disklist_slice *k = &s.lay.slice[s.slice];
    char size[24], name[DISKLIST_NAME + 4];
    int32_t x = c.x + 270;
    disklist_slice_name(&s.lay, s.slice, name);
    widgets_text(&w, x, c.y + 80, 15.0f, k->name[0] != '\0' ? k->name : name, widgets_colour(s.slice));
    widgets_text(&w, x, slice_control(c, 0).y + 21, 14.0f, "Name", look_ink());
    widgets_field(&w, slice_control(c, 0), k->label, !k->kept);
    widgets_text(&w, x, slice_control(c, 1).y + 21, 14.0f, "Format", look_ink());
    widgets_pair(&w, slice_control(c, 1), "XFS", "FAT", k->fat, !k->locked);
    widgets_text(&w, x, slice_control(c, 2).y + 21, 14.0f, "Size", look_ink());
    disklist_size(k->sectors * s.lay.sector, size, sizeof size);
    widgets_text(&w, slice_control(c, 2).x + 4, slice_control(c, 2).y + 21, 14.0f, size, look_ink());
    widgets_button(&w, stepper(c, 0), "−", false, !k->locked);
    widgets_button(&w, stepper(c, 1), "+", false, !k->locked);
    widgets_text(&w, x, slice_control(c, 3).y + 16, 13.0f, slice_note(k), look_grey());
}

static void draw_partition(void) {
    struct widgets w = pen();
    struct canvas_rect c = partition_card();
    struct widgets_part part[WIDGETS_PARTS];
    uint32_t slice_of[WIDGETS_PARTS], n = pie_parts(part, slice_of), d = chosen_disk();
    char title[96];
    snprintf(title, sizeof title, "Partition “%s”", d < s.list.disks ? disk_title(d) : s.chosen);
    draw_card(c, title);
    widgets_pie(&w, pie_rect(c), part, n);
    widgets_button(&w, pie_button(c, 0), "+", false, s.lay.count < DISKLIST_TABLE);
    widgets_button(&w, pie_button(c, 1), "−", false, s.slice < s.lay.count && !s.lay.slice[s.slice].locked);
    widgets_pair(&w, kind_pair(c), "GPT", "DOS", !s.lay.gpt, !s.lay.table_fixed);
    if (s.slice < s.lay.count) {
        draw_slice(c);
    } else {
        widgets_text(&w, c.x + 270, c.y + 80, 14.0f, "Pick a partition on the pie, or add one with +.", look_grey());
    }
    widgets_button(&w, foot(c, 0), "Apply", true, d < s.list.disks && disklist_layout_changed(&s.list, d, &s.lay));
    widgets_button(&w, foot(c, 1), "Cancel", false, true);
}

/* How many of the plan's steps make a filesystem: what will be erased. */
static uint32_t formats_planned(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < s.plan.count; i++) {
        n += s.plan.step[i].kind == PLAN_ASK && strncmp(s.plan.step[i].text, "format ", 7) == 0 ? 1u : 0u;
    }
    return n;
}

static void draw_confirm(void) {
    struct widgets w = pen();
    struct canvas_rect c = small_card();
    char line[96];
    draw_card(c, "Apply this layout?");
    snprintf(line, sizeof line, "%u partition(s) will be erased and formatted.", formats_planned());
    widgets_text(&w, c.x + PAD, c.y + 70, 13.0f, line, look_ink());
    widgets_text(&w, c.x + PAD, c.y + 92, 13.0f, "Partitions that did not change keep what they hold.", look_grey());
    widgets_button(&w, foot(c, 0), "Apply", true, true);
    widgets_button(&w, foot(c, 1), "Cancel", false, true);
}

static struct canvas_rect scan_card(void) {
    return card(460, 280);
}

/* The scan's options, as ScanDisk asked them: only look, or repair too. A
 * volume the system stands on is only looked at. */
static void draw_scan(void) {
    struct widgets w = pen();
    struct canvas_rect c = scan_card();
    uint32_t p = chosen_part();
    char title[96], line[96], size[32];
    bool guarded = p < s.list.parts && s.list.part[p].guarded;
    snprintf(title, sizeof title, "First Aid for \"%s\"", chosen_title());
    draw_card(c, title);
    disklist_size(chosen_bytes(), size, sizeof size);
    snprintf(line, sizeof line, "%s volume  \xe2\x80\xa2  %s", p < s.list.parts ? format_name(s.list.part[p].fstype) : "", size);
    widgets_text(&w, c.x + PAD, c.y + 64, 13.0f, line, look_ink());
    widgets_text(&w, c.x + PAD, c.y + 84, 12.0f, "Its filesystem is scanned for damage from end to end.", look_grey());
    widgets_text(&w, c.x + PAD, control(c, 1).y + 20, 13.0f, "What to do", look_ink());
    widgets_pair(&w, control(c, 1), "Scan only", "Scan and repair", s.scan_repairs && !guarded, !guarded);
    if (guarded) {
        widgets_text(&w, c.x + PAD, control(c, 1).y + 52, 12.0f, "The system runs from it: it is only scanned.", look_grey());
    }
    widgets_button(&w, foot(c, 0), "Start", true, true);
    widgets_button(&w, foot(c, 1), "Cancel", false, true);
    if (p < s.list.parts && strcmp(s.list.part[p].fstype, "xfs") == 0) {
        widgets_button(&w, foot(c, 2), "Defragment...", false, may_defrag());
    }
}

/* ── the defragmenter (plan K10.11) ────────────────────────────────────── */

#define CELL 13 /* a block of the grid and its gap */

static struct canvas_rect defrag_card(void) {
    return card((int32_t)DEFRAG_COLS * CELL + 2 * PAD - 1, 430);
}

/* A block's colour: free pale, used the fuller the deeper; one being read
 * amber, one being written green and beating, one moved teal. */
static canvas_color block_colour(uint8_t level, uint8_t mark) {
    uint32_t beat = (uint32_t)(seconds_now() * 6.0) & 1u;
    switch (mark) {
    case DEFRAG_READING:
        return canvas_rgba(240, 160, 40, 255);
    case DEFRAG_WRITING:
        return beat != 0 ? canvas_rgba(70, 215, 125, 255) : canvas_rgba(40, 165, 95, 255);
    case DEFRAG_MOVED:
        return canvas_rgba(40, 170, 190, 255);
    default:
        break;
    }
    return level == 0 ? widgets_free() : canvas_rgba(47, 111, 192, (uint8_t)(90u + level * 18u));
}

static void draw_the_blocks(struct canvas_rect c) {
    struct widgets w = pen();
    for (uint32_t i = 0; i < DEFRAG_CELLS; i++) {
        struct canvas_rect b = {c.x + PAD + (int32_t)(i % DEFRAG_COLS) * CELL, c.y + 92 + (int32_t)(i / DEFRAG_COLS) * CELL,
                                CELL - 2, CELL - 2};
        canvas_round_rect(w.canvas, b, 2, widgets_free()); /* under a pale one, so every block has the same ground */
        canvas_round_rect(w.canvas, b, 2, block_colour(s.seen.map.level[i], s.seen.map.mark[i]));
    }
}

/* The legend under the grid: a block of each colour and what it means. */
static void draw_the_legend(struct canvas_rect c, int32_t y) {
    static const struct {
        const char *name;
        uint8_t level, mark;
    } kinds[] = {{"Free", 0, DEFRAG_PLAIN}, {"Used", 8, DEFRAG_PLAIN}, {"In pieces", 0, DEFRAG_READING},
                 {"Being written", 0, DEFRAG_WRITING}, {"Moved", 0, DEFRAG_MOVED}};
    struct widgets w = pen();
    int32_t x = c.x + PAD;
    for (uint32_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        canvas_round_rect(w.canvas, (struct canvas_rect){x, y - 10, 11, 11}, 2, widgets_free());
        canvas_round_rect(w.canvas, (struct canvas_rect){x, y - 10, 11, 11}, 2, block_colour(kinds[i].level, kinds[i].mark));
        widgets_text(&w, x + 18, y, 12.0f, kinds[i].name, look_grey());
        x += 138;
    }
}

/* What the defragmenter is doing, in a line, and how far in thousandths (0 while it only looks). */
static uint32_t defrag_words(char *line, size_t room) {
    const struct defrag_job *j = &s.seen;
    switch (j->phase) {
    case DEFRAG_ANALYSING:
        snprintf(line, room, "Analysing: %u files looked at, %u in pieces", j->files, j->in_pieces);
        return 0;
    case DEFRAG_ANALYSED:
        if (j->in_pieces != 0) {
            snprintf(line, room, "%u of %u files lie in pieces.", j->in_pieces, j->files);
        } else {
            snprintf(line, room, "None of its %u files lies in pieces: there is nothing to do.", j->files);
        }
        return 0;
    case DEFRAG_MOVING:
        snprintf(line, room, "Moving %u of %u: %.60s", j->done + 1u, j->in_pieces, j->now);
        return j->in_pieces != 0 ? j->done * 1000u / j->in_pieces : 0;
    case DEFRAG_DONE:
        snprintf(line, room, "Done: %u of %u files rewritten into fewer pieces.", j->improved, j->in_pieces);
        return 1000u;
    case DEFRAG_FAILED:
        snprintf(line, room, "It could not be analysed: %s.", reason(j->failed));
        return 0;
    default:
        snprintf(line, room, " ");
        return 0;
    }
}

/* The defragmenter (Matt, 2026-12-29: as Windows 98's, more modern): the
 * volume as a grid of blocks, what is happening in words, how far, and the
 * buttons for where it is: Start after the analysis, Stop while it moves. */
static void draw_defrag(void) {
    struct widgets w = pen();
    struct canvas_rect c = defrag_card(), bar = {c.x + PAD, c.y + 318, c.w - 2 * PAD - 60, 12};
    char title[96], line[160], percent[16];
    uint32_t permille = defrag_words(line, sizeof line);
    const struct widgets_part done[2] = {{permille, widgets_accent(), false}, {1000u - permille, widgets_free(), false}};
    bool busy = s.seen.phase == DEFRAG_ANALYSING || s.seen.phase == DEFRAG_MOVING;
    snprintf(title, sizeof title, "Defragment \"%s\"", chosen_title());
    draw_card(c, title);
    widgets_text(&w, c.x + PAD, c.y + 66, 13.0f, line, look_ink());
    draw_the_blocks(c);
    draw_the_legend(c, c.y + 92 + (int32_t)DEFRAG_ROWS * CELL + 22);
    if (s.seen.phase == DEFRAG_ANALYSING) {
        widgets_busy(&w, bar, seconds_now());
    } else {
        widgets_bar(&w, bar, done, 2);
        snprintf(percent, sizeof percent, "%u%%", permille / 10u);
        widgets_text_right(&w, c.x + c.w - PAD, bar.y + 11, 14.0f, percent, look_ink());
    }
    widgets_text(&w, c.x + PAD, c.y + 356, 12.0f,
                 busy ? "Do not unplug the disk." : "A file is copied into free space in one piece, then takes the old one's place.", look_grey());
    widgets_button(&w, foot(c, 0), s.seen.phase == DEFRAG_MOVING ? "Stop" : "Start", true,
                   s.seen.phase == DEFRAG_MOVING || (s.seen.phase == DEFRAG_ANALYSED && s.seen.in_pieces != 0));
    widgets_button(&w, foot(c, 1), "Close", false, !busy);
}

/* The scan as it runs, as ScanDisk showed it: the drive with its light
 * blinking, how far it is as a bar and a number, and what it is doing. */
static void draw_scanning(void) {
    struct widgets w = pen();
    struct canvas_rect c = scan_card(), bar = {c.x + 104, c.y + 112, c.w - 104 - PAD - 56, 14};
    const struct widgets_part done[2] = {{s.scan_permille, widgets_accent(), false}, {1000u - s.scan_permille, widgets_free(), false}};
    bool lit = ((uint64_t)(seconds_now() * 5.0) & 1u) != 0; /* five flickers in two seconds */
    char title[96], percent[16];
    snprintf(title, sizeof title, "%s \"%s\"", s.scan_repairs ? "Scanning and repairing" : "Scanning", chosen_title());
    draw_card(c, title);
    widgets_drive(&w, (struct canvas_rect){c.x + PAD, c.y + 76, 64, 64}, true, widgets_accent());
    canvas_round_rect(w.canvas, (struct canvas_rect){c.x + PAD + 30, c.y + 97, 9, 9}, 4, /* on the drive's face, top right */
                      lit ? canvas_rgba(120, 255, 150, 255) : canvas_rgba(20, 70, 45, 255));
    widgets_text(&w, bar.x, c.y + 96, 13.0f, s.scan_what[0] != '\0' ? s.scan_what : "Starting", look_ink());
    widgets_bar(&w, bar, done, 2);
    snprintf(percent, sizeof percent, "%u%%", s.scan_permille / 10u);
    widgets_text_right(&w, c.x + c.w - PAD, bar.y + 12, 14.0f, percent, look_ink());
    widgets_text(&w, c.x + PAD, c.y + 190, 12.0f, "Do not unplug the disk.", look_grey());
}

static void draw_busy(void) {
    struct widgets w = pen();
    struct canvas_rect c = small_card();
    char line[80];
    if (s.scanning) {
        draw_scanning();
        return;
    }
    uint32_t step = s.step < s.plan.count ? s.step : s.plan.count - 1u;
    draw_card(c, "Working…");
    plan_say(&s.plan.step[step], line, sizeof line);
    widgets_text(&w, c.x + PAD, c.y + 76, 14.0f, line, look_ink());
    widgets_busy(&w, (struct canvas_rect){c.x + PAD, c.y + 100, c.w - 2 * PAD, 10}, seconds_now());
    widgets_text(&w, c.x + PAD, c.y + 140, 12.0f, "Do not unplug the disk.", look_grey());
}

static void draw_said(void) {
    struct widgets w = pen();
    struct canvas_rect c = small_card();
    char text[sizeof s.said];
    int32_t y = c.y + 76;
    draw_card(c, s.said_title != NULL ? s.said_title : (s.said_bad ? "It did not work" : "Done"));
    snprintf(text, sizeof text, "%s", s.said);
    for (char *line = text, *end; line != NULL; line = end != NULL ? end + 1 : NULL, y += 20) {
        end = strchr(line, '\n');
        if (end != NULL) {
            *end = '\0';
        }
        widgets_text(&w, c.x + PAD, y, 13.0f, line, look_ink());
    }
    widgets_button(&w, foot(c, 0), "OK", true, true);
}

static void draw_sheet(void) {
    switch (s.sheet) {
    case SHEET_ERASE:
        draw_erase();
        break;
    case SHEET_PARTITION:
        draw_partition();
        break;
    case SHEET_CONFIRM:
        draw_confirm();
        break;
    case SHEET_BUSY:
        draw_busy();
        break;
    case SHEET_SAID:
        draw_said();
        break;
    case SHEET_SCAN:
        draw_scan();
        break;
    case SHEET_DEFRAG:
        draw_defrag();
        break;
    default:
        break;
    }
}

static const char *act_name(enum act a) {
    bool unmount = false;
    switch (a) {
    case ACT_MOUNT:
        (void)may_mount(&unmount);
        return unmount ? "Unmount" : "Mount";
    case ACT_SCAN:
        return "Scan and repair...";
    case ACT_DEFRAG:
        return "Defragment...";
    case ACT_PARTITION:
        return "Partition...";
    case ACT_ERASE:
        return "Erase...";
    default:
        return "Safely remove";
    }
}

static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        if (!s.dialog) {
            draw_toolbar();
            draw_sidebar();
            draw_detail();
        }
        draw_sheet();
        ui_popup_draw(&s.popup, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── the work ──────────────────────────────────────────────────────────── */

static int ask_the_kernel(const char *line) {
    int fd = open("/proc/diskctl", O_WRONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? write(fd, line, strlen(line)) : -1;
    int failed = n < 0 ? errno : 0;
    if (fd >= 0) {
        close(fd);
    }
    return failed;
}

/* One step done: 0, or the errno it ended with. */
static int run_step(const struct plan_step *st) {
    char source[sizeof st->text + 8];
    if (st->kind == PLAN_UNMOUNT) {
        return umount(st->text) == 0 ? 0 : errno;
    }
    if (st->kind == PLAN_ASK) {
        return ask_the_kernel(st->text);
    }
    snprintf(source, sizeof source, "/dev/%s", st->text);
    return mount(source, st->at, st->fstype, 0, NULL) == 0 ? 0 : errno;
}

/* The worker thread: the plan's steps in order, stopping at the first that
 * fails. It ends by setting `finished`, which the window's loop waits for
 * and then joins it (work_ended). */
static void *work(void *unused) {
    (void)unused;
    for (s.step = 0; s.step < s.plan.count; s.step++) {
        int failed = run_step(&s.plan.step[s.step]);
        if (failed != 0) {
            s.failed = failed;
            break;
        }
    }
    s.finished = true;
    return NULL;
}

static void say(bool bad, const char *text) {
    snprintf(s.said, sizeof s.said, "%s", text);
    s.said_bad = bad;
    s.said_title = NULL;
    s.sheet = SHEET_SAID;
}

static void start_the_plan(void) {
    s.step = 0;
    s.failed = 0;
    s.finished = false;
    if (s.plan.count == 0 || pthread_create(&s.worker, NULL, work, NULL) != 0) {
        say(true, "The work could not be started.");
        return;
    }
    s.sheet = SHEET_BUSY;
}

/* Why the kernel refused, in words a person can act on. */
static const char *reason(int failed) {
    switch (failed) {
    case EPERM:
    case EACCES:
        return "it is protected (the system runs from it), or you are not root";
    case EBUSY:
        return "it is in use: close what has files open on it";
    case ENOTSUP:
        return "the disk has more partitions than RIO rewrites";
    case EINVAL:
        return "it does not fit: too small, or outside the disk";
    case ENODEV:
    case EIO:
        return "the disk did not answer";
    default:
        return strerror(failed);
    }
}

/* The kernel's lines about the scan that runs or ran: how far, doing what,
 * and its report (`progress <thousandths> <what>`, `report <text>`). */
static void read_the_scan(char *report, size_t room) {
    char text[1024];
    const char *line;
    unsigned permille = 0;
    report[0] = '\0';
    if (!read_text("/proc/diskctl", text, sizeof text)) {
        return;
    }
    line = strstr(text, "\nprogress ");
    if (line != NULL && sscanf(line, "\nprogress %u %63[^\n]", &permille, s.scan_what) >= 1) {
        s.scan_permille = permille > 1000u ? 1000u : permille;
    }
    line = strstr(text, "\nreport ");
    if (line != NULL) {
        char found[512] = "";
        (void)sscanf(line, "\nreport %*s %511[^\n]", found); /* past "xfs" or "vfat" */
        snprintf(report, room, "%s", found);
    }
}

/* The scan's end said: nothing found, what was found (and repaired), or why
 * it could not be done. The report's commas become lines. */
static void scan_ended(void) {
    char report[512], text[240];
    unsigned found = 0;
    bool clean, dirty = s.failed == EUCLEAN;
    read_the_scan(report, sizeof report);
    s.scanning = false;
    (void)sscanf(report, "found %u", &found);
    clean = (s.failed == 0 || dirty) && found == 0;
    if (s.failed != 0 && !dirty) {
        snprintf(text, sizeof text, "The scan did not finish:\n%s.", reason(s.failed));
    } else if (clean) {
        snprintf(text, sizeof text, "Nothing is wrong with it.");
    } else {
        const char *list = strchr(report, ':');
        snprintf(text, sizeof text, "%u thing%s %s.\n%.150s", found, found == 1 ? "" : "s",
                 s.scan_repairs ? "found and repaired" : "found; nothing was changed", list != NULL ? list + 2 : "");
    }
    for (char *c = text; *c != '\0'; c++) {
        if (c[0] == ',' && c[1] == ' ') {
            c[0] = ' ', c[1] = '\n';
        }
    }
    say(s.failed != 0 && !dirty, text);
    s.said_title = clean ? "No problems found" : (s.failed != 0 && !dirty ? "Not scanned" : (s.scan_repairs ? "Repaired" : "Problems found"));
}

/* The worker has finished: joined, the list read again, the outcome said.
 * A mount that failed after the rest worked is said as done, with that. */
static void work_ended(void) {
    char what[80], text[200];
    uint32_t step = s.step < s.plan.count ? s.step : s.plan.count - 1u;
    pthread_join(s.worker, NULL);
    s.finished = false;
    s.text[0] = '\0';
    read_the_disks();
    plan_say(&s.plan.step[step], what, sizeof what);
    if (s.scanning) {
        scan_ended();
        return;
    }
    if (s.failed == 0 && s.plan.step[s.plan.count - 1u].kind == PLAN_MOUNT) {
        snprintf(text, sizeof text, "It is ready to use at %s.", s.plan.step[s.plan.count - 1u].at);
        say(false, text);
    } else if (s.failed == 0) {
        say(false, "Everything was done.");
    } else if (s.plan.step[step].kind == PLAN_MOUNT) {
        snprintf(text, sizeof text, "Done, but it was not mounted: %s.", reason(s.failed));
        say(false, text);
    } else {
        snprintf(text, sizeof text, "%s %s.", what, reason(s.failed));
        say(true, text);
    }
}

/* ── events ────────────────────────────────────────────────────────────── */

/* The defragmenter opened on the picked-out volume: the analysis starts at once. */
static void open_defrag(void) {
    uint32_t p = chosen_part();
    if (!may_defrag()) {
        return;
    }
    defrag_analyse(&job, s.list.part[p].mount);
    defrag_look(&job, &s.seen);
    s.sheet = SHEET_DEFRAG;
}

static void press_defrag(int32_t x, int32_t y) {
    struct canvas_rect c = defrag_card();
    bool busy = s.seen.phase == DEFRAG_ANALYSING || s.seen.phase == DEFRAG_MOVING;
    if (widgets_inside(foot(c, 0), x, y) && s.seen.phase == DEFRAG_MOVING) {
        job.stop = true; /* it ends after the file in hand */
    } else if (widgets_inside(foot(c, 0), x, y) && s.seen.phase == DEFRAG_ANALYSED && s.seen.in_pieces != 0) {
        defrag_move(&job);
    } else if (widgets_inside(foot(c, 1), x, y) && !busy) {
        defrag_settle(&job);
        s.sheet = SHEET_NONE;
        s.text[0] = '\0';
        read_the_disks();
    }
}

static void open_scan(void) {
    if (may_scan()) {
        s.scan_repairs = false;
        s.sheet = SHEET_SCAN;
    }
}

/* The scan started: one question to the kernel, asked by the worker while
 * the window shows how far it is. */
static void start_the_scan(void) {
    uint32_t p = chosen_part();
    bool repair = s.scan_repairs && p < s.list.parts && !s.list.part[p].guarded;
    if (p >= s.list.parts) {
        return;
    }
    s.plan = (struct plan){.count = 1};
    s.plan.step[0].kind = PLAN_ASK;
    snprintf(s.plan.step[0].text, sizeof s.plan.step[0].text, "%s %s", repair ? "repair" : "check", s.list.part[p].name);
    s.scan_repairs = repair;
    s.scan_permille = 0, s.scan_what[0] = '\0';
    s.scanning = true;
    start_the_plan();
    s.scanning = s.sheet == SHEET_BUSY;
}

static void press_scan(int32_t x, int32_t y) {
    struct canvas_rect c = scan_card();
    if (widgets_inside(control(c, 1), x, y)) {
        s.scan_repairs = widgets_pair_second(control(c, 1), x);
    } else if (widgets_inside(foot(c, 0), x, y)) {
        start_the_scan();
    } else if (widgets_inside(foot(c, 1), x, y)) {
        s.sheet = SHEET_NONE;
    } else if (widgets_inside(foot(c, 2), x, y) && may_defrag()) {
        open_defrag();
    }
}

static void open_erase(void) {
    uint32_t p = chosen_part(), d = chosen_disk();
    if (!may_erase()) {
        return;
    }
    s.erase.fat = !xfs_fits() || (p < s.list.parts && strcmp(s.list.part[p].fstype, "vfat") == 0);
    s.erase.gpt = d == s.list.disks || strcmp(s.list.disk[d].table, "dos") != 0;
    snprintf(s.erase.label, sizeof s.erase.label, "%s", p < s.list.parts ? s.list.part[p].label : "");
    disklist_label(s.erase.label, s.erase.fat, s.erase.label, sizeof s.erase.label);
    s.sheet = SHEET_ERASE;
}

static void do_erase(void) {
    uint32_t p = chosen_part(), d = chosen_disk();
    bool planned = p < s.list.parts && !disklist_is_whole(&s.list, p)
                       ? plan_erase_volume(&s.list, p, s.erase.fat, s.erase.label, &s.plan)
                       : plan_erase_disk(&s.list, d, s.erase.gpt, s.erase.fat, s.erase.label, &s.plan);
    if (!planned || !fat_fits()) {
        say(true, "This cannot be erased.");
        return;
    }
    start_the_plan();
}

static void close_sheet(void) {
    s.sheet = SHEET_NONE;
}

static void press_erase(int32_t x, int32_t y) {
    struct canvas_rect c = erase_card();
    if (widgets_inside(control(c, 1), x, y) && xfs_fits()) {
        s.erase.fat = widgets_pair_second(control(c, 1), x);
        disklist_label(s.erase.label, s.erase.fat, s.erase.label, sizeof s.erase.label);
    } else if (widgets_inside(control(c, 2), x, y) && chosen_part() == s.list.parts) {
        s.erase.gpt = !widgets_pair_second(control(c, 2), x);
    } else if (widgets_inside(foot(c, 0), x, y)) {
        do_erase();
    } else if (widgets_inside(foot(c, 1), x, y)) {
        close_sheet();
    }
}

static void open_partition(void) {
    uint32_t d = chosen_disk();
    if (d == s.list.disks) {
        return;
    }
    disklist_layout_of(&s.list, d, &s.lay);
    s.slice = s.lay.count;
    s.sheet = SHEET_PARTITION;
}

/* How far one press of a stepper moves a slice's end: a thirty-second of the disk. */
static int64_t step_mib(void) {
    int64_t mib = (int64_t)(s.lay.disk_sectors * s.lay.sector / 1048576u / 32u);
    return mib < 1 ? 1 : mib;
}

/* "+": the picked-out slice halved, or with none picked out the largest gap taken. */
static void add_a_slice(void) {
    uint64_t first = 0;
    if (s.slice < s.lay.count && disklist_layout_split(&s.lay, s.slice)) {
        s.slice++;
    } else if (disklist_layout_gap(&s.lay, &first) != 0 && disklist_layout_add(&s.lay, false)) {
        for (s.slice = 0; s.slice < s.lay.count && s.lay.slice[s.slice].first != first; s.slice++) {
        }
    }
}

/* A press on the picked-out slice's controls. */
static void press_slice(struct canvas_rect c, int32_t x, int32_t y) {
    struct disklist_slice *k = &s.lay.slice[s.slice];
    if (widgets_inside(slice_control(c, 1), x, y) && !k->locked) {
        k->fat = widgets_pair_second(slice_control(c, 1), x);
        k->kept = false;
        disklist_label(k->label, k->fat, k->label, sizeof k->label);
    } else if (widgets_inside(stepper(c, 0), x, y)) {
        (void)disklist_layout_resize(&s.lay, s.slice, -step_mib());
    } else if (widgets_inside(stepper(c, 1), x, y)) {
        (void)disklist_layout_resize(&s.lay, s.slice, step_mib());
    }
}

static void apply_asked(void) {
    uint32_t d = chosen_disk();
    if (d < s.list.disks && disklist_layout_changed(&s.list, d, &s.lay) && plan_layout(&s.lay, &s.plan)) {
        s.sheet = SHEET_CONFIRM;
    }
}

static void press_partition(int32_t x, int32_t y) {
    struct canvas_rect c = partition_card();
    struct widgets_part part[WIDGETS_PARTS];
    uint32_t slice_of[WIDGETS_PARTS], n = pie_parts(part, slice_of), hit = widgets_pie_at(pie_rect(c), part, n, x, y);
    if (hit < n) {
        s.slice = slice_of[hit];
    } else if (widgets_inside(pie_button(c, 0), x, y)) {
        add_a_slice();
    } else if (widgets_inside(pie_button(c, 1), x, y) && disklist_layout_remove(&s.lay, s.slice)) {
        s.slice = s.lay.count;
    } else if (widgets_inside(kind_pair(c), x, y)) {
        (void)disklist_layout_kind(&s.lay, !widgets_pair_second(kind_pair(c), x));
    } else if (widgets_inside(foot(c, 0), x, y)) {
        apply_asked();
    } else if (widgets_inside(foot(c, 1), x, y)) {
        close_sheet();
    } else if (s.slice < s.lay.count) {
        press_slice(c, x, y);
    }
}

/* False when the program is to end: the formatter alone, its work said. */
static bool press_sheet(int32_t x, int32_t y) {
    struct canvas_rect c = small_card();
    if (s.sheet == SHEET_ERASE) {
        bool closing = s.dialog && widgets_inside(foot(erase_card(), 1), x, y);
        press_erase(x, y);
        return !closing;
    }
    if (s.sheet == SHEET_PARTITION) {
        press_partition(x, y);
    } else if (s.sheet == SHEET_SCAN) {
        press_scan(x, y);
    } else if (s.sheet == SHEET_DEFRAG) {
        press_defrag(x, y);
    } else if (s.sheet == SHEET_CONFIRM && widgets_inside(foot(c, 0), x, y)) {
        start_the_plan();
    } else if (s.sheet == SHEET_CONFIRM && widgets_inside(foot(c, 1), x, y)) {
        s.sheet = SHEET_PARTITION;
    } else if (s.sheet == SHEET_SAID && widgets_inside(foot(c, 0), x, y)) {
        close_sheet();
        return !s.dialog;
    }
    return true;
}

/* The toolbar's mount button: done at once, since neither takes long. */
static void mount_or_unmount(void) {
    bool unmount = false;
    uint32_t p = chosen_part();
    struct plan one = {0};
    char text[160];
    int failed;
    if (!may_mount(&unmount)) {
        return;
    }
    (void)plan_mount_or_unmount(&s.list, p, &one);
    failed = run_step(&one.step[0]);
    if (failed != 0) {
        snprintf(text, sizeof text, "%s: %s.", unmount ? "It was not unmounted" : "It was not mounted", reason(failed));
        say(true, text);
    }
    s.text[0] = '\0';
    read_the_disks();
}

/* **Safely remove**: the kernel writes what is owed, unmounts the disk's
 * volumes and says when it may be pulled out. Done at once; said either way. */
static void safely_remove(uint32_t d) {
    char line[48], text[240];
    int failed;
    if (d >= s.list.disks) {
        return;
    }
    snprintf(line, sizeof line, "eject %s", s.list.disk[d].name);
    failed = ask_the_kernel(line);
    if (failed != 0) {
        snprintf(text, sizeof text, "It is not safe to remove yet:\n%s.", reason(failed));
    } else {
        snprintf(text, sizeof text, "Everything is written.\n\"%s\" can be pulled out now.", disk_title(d));
    }
    say(failed != 0, text);
    s.said_title = failed != 0 ? "Not removed" : "Safe to remove";
    s.text[0] = '\0';
    read_the_disks();
}

/* The row of the sidebar at (x, y) picked out; false when there is none there. */
static bool choose_the_row_at(int32_t x, int32_t y) {
    for (uint32_t i = 0; i < s.rows && x < SIDE_W; i++) {
        const struct row *r = &s.row[i];
        if (r->kind != ROW_HEAD && y >= r->y && y < r->y + ROW_H) {
            s.chosen_disk = r->kind == ROW_DISK;
            snprintf(s.chosen, sizeof s.chosen, "%s",
                     s.chosen_disk ? s.list.disk[r->index].name : s.list.part[r->index].name);
            return true;
        }
    }
    return false;
}

/* A right press on a row of the sidebar: it is picked out, and the menu of
 * what may be done with it opens there. */
static void open_menu(int32_t x, int32_t y) {
    bool unmount = false;
    uint32_t d, n = 0;
    if (!choose_the_row_at(x, y)) {
        return;
    }
    d = chosen_disk();
    if (may_mount(&unmount)) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_MOUNT};
    }
    if (may_scan()) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_SCAN};
    }
    if (may_defrag()) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_DEFRAG};
    }
    if (s.chosen_disk && d < s.list.disks) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_PARTITION};
    }
    if (may_erase()) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_ERASE};
    }
    if (d < s.list.disks && external(d)) {
        s.popup_item[n++] = (struct ui_popup_item){.id = ACT_EJECT};
    }
    for (uint32_t i = 0; i < n; i++) {
        s.popup_item[i].label = act_name((enum act)s.popup_item[i].id);
    }
    ui_popup_open(&s.popup, &s.font, s.popup_item, n, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT}, x, y);
}

/* What the menu's chosen row does. */
static void do_act(uint32_t act) {
    switch (act) {
    case ACT_MOUNT:
        mount_or_unmount();
        break;
    case ACT_SCAN:
        open_scan();
        break;
    case ACT_DEFRAG:
        open_defrag();
        break;
    case ACT_PARTITION:
        open_partition();
        break;
    case ACT_ERASE:
        open_erase();
        break;
    case ACT_EJECT:
        safely_remove(chosen_disk());
        break;
    default:
        break;
    }
}

static void press_window(int32_t x, int32_t y) {
    if (widgets_inside(tool(3), x, y)) {
        open_scan();
    } else if (widgets_inside(tool(2), x, y)) {
        open_partition();
    } else if (widgets_inside(tool(1), x, y)) {
        open_erase();
    } else if (widgets_inside(tool(0), x, y)) {
        mount_or_unmount();
    }
    (void)choose_the_row_at(x, y);
}

/* False when the program is to end. */
static bool on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0, stay = true;
    bool right = (ev->buttons & 4u) != 0 && (s.buttons & 4u) == 0; /* bit 2: the right button */
    struct ui_popup_result menu = ui_popup_pointer(&s.popup, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (menu.taken) {
        do_act(menu.chosen);
        if (menu.changed || menu.chosen != 0) {
            draw();
        }
        return true;
    }
    if (s.sheet == SHEET_BUSY || (!pressed && !right)) {
        return true;
    }
    if (right && s.sheet == SHEET_NONE && !s.dialog) {
        open_menu(ev->x, ev->y);
    } else if (!pressed) {
        return true;
    } else if (s.sheet != SHEET_NONE) {
        stay = press_sheet(ev->x, ev->y);
    } else {
        press_window(ev->x, ev->y);
    }
    draw();
    return stay;
}

/* The text the keys go to: the erase sheet's name, or a new slice's. */
static char *typed_into(bool *fat) {
    if (s.sheet == SHEET_ERASE) {
        *fat = s.erase.fat;
        return s.erase.label;
    }
    if (s.sheet == SHEET_PARTITION && s.slice < s.lay.count && !s.lay.slice[s.slice].kept) {
        *fat = s.lay.slice[s.slice].fat;
        return s.lay.slice[s.slice].label;
    }
    return NULL;
}

static void on_key(uint32_t keysym) {
    bool fat = false;
    char *text = typed_into(&fat), typed[32];
    size_t len = text != NULL ? strlen(text) : 0;
    if (keysym == KEY_ESCAPE && (s.sheet == SHEET_ERASE || s.sheet == SHEET_PARTITION) && !s.dialog) {
        close_sheet();
    } else if (keysym == KEY_RETURN && s.sheet == SHEET_ERASE) {
        do_erase();
    } else if (text != NULL && keysym == KEY_BACKSPACE && len > 0) {
        text[len - 1] = '\0';
    } else if (text != NULL && keysym >= 0x20u && keysym <= 0x7eu) {
        snprintf(typed, sizeof typed, "%s%c", text, (char)keysym);
        disklist_label(typed, fat, text, 16);
    }
    draw();
}

static void take_size(int32_t width, int32_t height) {
    if (!s.dialog && width >= 780 && height >= 500 && ui_window_resize(&s.ui, &s.win, width, height) == 0) {
        draw();
    }
}

/* What a second brings: the worker's end, the busy bar's next place, a disk come or gone. */
static void tick(void) {
    if (s.sheet == SHEET_DEFRAG) {
        defrag_look(&job, &s.seen);
        draw();
        return;
    }
    if (s.sheet == SHEET_BUSY) {
        char unused[8];
        if (s.scanning) {
            read_the_scan(unused, sizeof unused);
        }
        if (s.finished) {
            work_ended();
        }
        draw();
    } else if (read_the_disks()) {
        if (s.sheet == SHEET_PARTITION || s.sheet == SHEET_CONFIRM || (s.sheet == SHEET_ERASE && !s.dialog)) {
            close_sheet(); /* what it was about may have changed under it */
        }
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    double ticked = seconds_now();
    for (;;) {
        bool live = s.sheet == SHEET_BUSY || s.sheet == SHEET_DEFRAG; /* something moves: drawn many times a second */
        bool held = s.sheet == SHEET_BUSY || (s.sheet == SHEET_DEFRAG && (s.seen.phase == DEFRAG_ANALYSING || s.seen.phase == DEFRAG_MOVING));
        int got = ui_next_event(&s.ui, &ev, live ? 60 : 250);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE && !held)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER && !on_pointer(&ev)) {
            return;
        }
        if (got == 1 && ev.kind == EV_KEY && ev.down != 0 && s.sheet != SHEET_BUSY) {
            on_key(ev.keysym);
        } else if (got == 1 && ev.kind == EV_LOOK) {
            draw();
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        }
        if (live || seconds_now() - ticked >= 1.0) {
            ticked = seconds_now();
            tick();
        }
    }
}

/* ── the program ───────────────────────────────────────────────────────── */

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* The formatter alone, for the disk or volume named: false when there is no such thing to format. */
static bool begin_the_formatter(const char *name) {
    s.dialog = true;
    snprintf(s.chosen, sizeof s.chosen, "%s", name);
    s.chosen_disk = disk_named(name) < s.list.disks;
    if ((!s.chosen_disk && part_named(name) == s.list.parts) || !may_erase()) {
        return false;
    }
    open_erase();
    return true;
}

/* Safely remove alone (the desktop's right-click menu): done, and said in a small window. */
static void begin_the_removal(const char *disk) {
    s.dialog = true;
    safely_remove(disk_named(disk));
    if (s.sheet != SHEET_SAID) {
        say(true, "There is no such disk any more.");
    }
}

/* What the desktop shows when a disk was pulled out with a volume still
 * mounted (Matt, 2026-12-29): what may be lost, and what to do next time. */
static void begin_the_warning(const char *model) {
    char text[240];
    s.dialog = true;
    snprintf(text, sizeof text,
             "\"%s\" was pulled out while it was in use.\nWhat was written in the last moments may be missing\n"
             "or damaged on it.\n\nNext time right-click the disk and pick Safely remove.", model);
    say(true, text);
    s.said_title = "Removed without Safely remove";
}

/* **A disk opened by a person** (`rio-disks -open <volume>`, what the
 * desktop's icon of a volume that is not mounted starts; Matt, 2026-12-29:
 * a disk is mounted "on first open", not when it is plugged in): the kernel
 * is asked to mount it, and Files is started where it then is. Returns only
 * when that could not be done, and Disk Utility's own window opens instead,
 * where the disk and what is wrong with it can be seen. */
static void open_a_volume(const char *name) {
    static char disks[8192];
    char line[64], at[96];
    int failed;
    snprintf(line, sizeof line, "mount %s\n", name);
    failed = ask_the_kernel(line);
    if (failed == 0 && read_text("/proc/disks", disks, sizeof disks) && plan_mounted_at(disks, name, at, sizeof at)) {
        execl("/usr/bin/rio-files", "rio-files", at, (char *)NULL);
    }
    fprintf(stderr, "rio-disks: %s could not be opened: %s\n", name, strerror(failed != 0 ? failed : errno));
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    bool formatter = argc == 3 && strcmp(argv[1], "-format") == 0;
    bool removal = argc == 3 && strcmp(argv[1], "-eject") == 0, warning = argc == 3 && strcmp(argv[1], "-pulled") == 0;
    bool small = formatter || removal || warning;
    if (argc == 3 && strcmp(argv[1], "-open") == 0) {
        open_a_volume(argv[2]);
    }
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-disks: no font\n");
        return 1;
    }
    read_the_disks();
    if (formatter && !begin_the_formatter(argv[2])) {
        fprintf(stderr, "rio-disks: %s cannot be formatted\n", argv[2]);
        return 1;
    }
    if (removal) {
        begin_the_removal(argv[2]);
    } else if (warning) {
        begin_the_warning(argv[2]);
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, small ? DIALOG_W : START_W,
                                                 formatter ? DIALOG_H : (small ? NOTE_H : START_H),
                                                 formatter ? "Disk Utility: Format" : (small ? "Disk Utility: Removal" : "Disk Utility")) != 0) {
        fprintf(stderr, "rio-disks: %s\n", strerror(errno));
        return 1;
    }
    if (!small) {
        ui_window_resizable(&s.ui, &s.win);
    }
    draw();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
