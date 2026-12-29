#include "disklist.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIB 1048576ull
#define SMALLEST_MIB 4ull

/* The next word of a line into `out`, the line moved past it. */
static bool word(const char **line, char *out, size_t room) {
    const char *p = *line;
    size_t n = 0;
    while (*p == ' ') {
        p++;
    }
    while (*p != '\0' && *p != ' ' && *p != '\n') {
        if (n + 1 < room) {
            out[n++] = *p;
        }
        p++;
    }
    out[n] = '\0';
    *line = p;
    return n != 0;
}

/* What is left of the line, without its newline: a model or a label, which
 * may have spaces. "-" is none. */
static void rest(const char *line, char *out, size_t room) {
    size_t n = 0;
    while (*line == ' ') {
        line++;
    }
    while (line[n] != '\0' && line[n] != '\n' && n + 1 < room) {
        out[n] = line[n];
        n++;
    }
    out[n] = '\0';
    if (strcmp(out, "-") == 0) {
        out[0] = '\0';
    }
}

static uint64_t number(const char **line) {
    char w[24];
    return word(line, w, sizeof w) ? strtoull(w, NULL, 10) : 0;
}

static void disk_line(const char *line, struct disklist *l) {
    struct disklist_disk *d = &l->disk[l->disks];
    if (l->disks == DISKLIST_DISKS || !word(&line, d->name, sizeof d->name) ||
        !word(&line, d->kind, sizeof d->kind)) {
        return;
    }
    d->bytes = number(&line);
    d->sector = (uint32_t)number(&line);
    if (d->sector != 0 && word(&line, d->table, sizeof d->table) && word(&line, d->role, sizeof d->role)) {
        rest(line, d->model, sizeof d->model);
        l->disks++;
    }
}

static void take_flags(struct disklist_part *p, const char *flags) {
    p->mounted = strstr(flags, "mounted") != NULL;
    p->readonly = strstr(flags, "ro,") != NULL || strcmp(flags + (strlen(flags) >= 2 ? strlen(flags) - 2 : 0), "ro") == 0;
    p->root = strstr(flags, "root") != NULL;
    p->boot = strstr(flags, "boot") != NULL;
    p->guarded = strstr(flags, "protected") != NULL;
}

static void part_line(const char *line, struct disklist *l) {
    struct disklist_part *p = &l->part[l->parts];
    char flags[64];
    if (l->parts == DISKLIST_PARTS || !word(&line, p->name, sizeof p->name) ||
        !word(&line, p->disk, sizeof p->disk)) {
        return;
    }
    p->first = number(&line);
    p->sectors = number(&line);
    if (!word(&line, p->fstype, sizeof p->fstype) || !word(&line, flags, sizeof flags) ||
        !word(&line, p->mount, sizeof p->mount)) {
        return;
    }
    if (strcmp(p->mount, "-") == 0) {
        p->mount[0] = '\0';
    }
    take_flags(p, flags);
    rest(line, p->label, sizeof p->label);
    l->parts++;
}

void disklist_parse(const char *text, struct disklist *out) {
    memset(out, 0, sizeof *out);
    while (text != NULL && *text != '\0') {
        const char *end = strchr(text, '\n');
        if (strncmp(text, "disk ", 5) == 0) {
            disk_line(text + 5, out);
        } else if (strncmp(text, "part ", 5) == 0) {
            part_line(text + 5, out);
        }
        text = end != NULL ? end + 1 : text + strlen(text);
    }
}

uint32_t disklist_parts_of(const struct disklist *l, uint32_t d, uint32_t out[DISKLIST_TABLE]) {
    uint32_t n = 0;
    for (uint32_t p = 0; d < l->disks && p < l->parts && n < DISKLIST_TABLE; p++) {
        uint32_t at = n;
        if (strcmp(l->part[p].disk, l->disk[d].name) != 0) {
            continue;
        }
        while (at > 0 && l->part[out[at - 1]].first > l->part[p].first) {
            out[at] = out[at - 1];
            at--;
        }
        out[at] = p;
        n++;
    }
    return n;
}

bool disklist_is_whole(const struct disklist *l, uint32_t p) {
    return p < l->parts && strcmp(l->part[p].name, l->part[p].disk) == 0;
}

void disklist_size(uint64_t bytes, char *out, size_t room) {
    static const char *const unit[] = {"bytes", "KiB", "MiB", "GiB", "TiB"};
    double v = (double)bytes;
    uint32_t u = 0;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        u++;
    }
    snprintf(out, room, u == 0 || v >= 100.0 ? "%.0f %s" : (v >= 10.0 ? "%.1f %s" : "%.2f %s"), v, unit[u]);
}

/* ── a layout being edited ─────────────────────────────────────────────── */

static uint64_t mib_sectors(const struct disklist_layout *y) {
    return MIB / y->sector;
}

/* Where partitions may lie, as the kernel's writer has it (parttable.c):
 * from the first mebibyte; to the last sector a DOS table can name, or to
 * before a GPT's far copy; the end on a mebibyte. */
static void set_room(struct disklist_layout *y) {
    uint64_t end = y->disk_sectors;
    if (y->gpt) {
        uint64_t far_copy = 16384u / y->sector + 1u;
        end = end > far_copy ? end - far_copy : 0;
    } else if (end > 0xffffffffull) {
        end = 0xffffffffull;
    }
    y->from = mib_sectors(y);
    y->until = end / mib_sectors(y) * mib_sectors(y);
}

static void keep_slice(struct disklist_layout *y, const struct disklist_part *p) {
    struct disklist_slice *s = &y->slice[y->count++];
    *s = (struct disklist_slice){.first = p->first, .sectors = p->sectors, .kept = true,
                                 .fat = strcmp(p->fstype, "vfat") == 0,
                                 .locked = p->guarded || p->mounted};
    snprintf(s->name, sizeof s->name, "%s", p->name);
    snprintf(s->label, sizeof s->label, "%s", p->label);
    y->table_fixed = y->table_fixed || s->locked;
}

void disklist_layout_of(const struct disklist *l, uint32_t d, struct disklist_layout *out) {
    uint32_t parts[DISKLIST_TABLE];
    uint32_t n = disklist_parts_of(l, d, parts);
    memset(out, 0, sizeof *out);
    if (d >= l->disks) {
        return;
    }
    snprintf(out->disk, sizeof out->disk, "%s", l->disk[d].name);
    out->sector = l->disk[d].sector;
    out->disk_sectors = l->disk[d].bytes / out->sector;
    out->gpt = strcmp(l->disk[d].table, "dos") != 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!disklist_is_whole(l, parts[i])) {
            keep_slice(out, &l->part[parts[i]]);
        } else if (l->part[parts[i]].guarded || l->part[parts[i]].mounted) {
            out->table_fixed = true; /* the disk whole is in use: no table may be put on it */
        }
    }
    set_room(out);
}

bool disklist_layout_kind(struct disklist_layout *y, bool gpt) {
    if (y->table_fixed || y->gpt == gpt) {
        return false;
    }
    y->gpt = gpt;
    set_room(y);
    for (uint32_t i = 0; i < y->count; i++) {
        y->slice[i].kept = false;
    }
    while (y->count > 0 && y->slice[y->count - 1].first + y->slice[y->count - 1].sectors > y->until) {
        struct disklist_slice *last = &y->slice[y->count - 1];
        if (last->first + 4u * mib_sectors(y) > y->until) {
            y->count--; /* nothing of it fits any more */
        } else {
            last->sectors = y->until - last->first;
        }
    }
    return true;
}

uint64_t disklist_layout_gap(const struct disklist_layout *y, uint64_t *first) {
    uint64_t best = 0, at = y->from;
    *first = y->from;
    for (uint32_t i = 0; i <= y->count; i++) {
        uint64_t end = i < y->count ? y->slice[i].first : y->until;
        uint64_t from = (at + mib_sectors(y) - 1) / mib_sectors(y) * mib_sectors(y);
        uint64_t to = end / mib_sectors(y) * mib_sectors(y);
        if (to > from && to - from > best) {
            best = to - from;
            *first = from;
        }
        at = i < y->count ? y->slice[i].first + y->slice[i].sectors : at;
    }
    return best;
}

/* Puts a new slice in, keeping the slices in the order they lie. */
static void insert(struct disklist_layout *y, uint64_t first, uint64_t sectors, bool fat) {
    uint32_t at = y->count;
    while (at > 0 && y->slice[at - 1].first > first) {
        y->slice[at] = y->slice[at - 1];
        at--;
    }
    y->slice[at] = (struct disklist_slice){.first = first, .sectors = sectors, .fat = fat};
    y->count++;
}

bool disklist_layout_add(struct disklist_layout *y, bool fat) {
    uint64_t first = 0, gap = disklist_layout_gap(y, &first);
    if (y->count == DISKLIST_TABLE || gap < SMALLEST_MIB * mib_sectors(y)) {
        return false;
    }
    insert(y, first, gap, fat);
    return true;
}

bool disklist_layout_split(struct disklist_layout *y, uint32_t i) {
    struct disklist_slice *s = &y->slice[i < y->count ? i : 0];
    uint64_t half;
    if (i >= y->count || s->locked || y->count == DISKLIST_TABLE) {
        return false;
    }
    half = s->sectors / 2 / mib_sectors(y) * mib_sectors(y);
    if (half < SMALLEST_MIB * mib_sectors(y)) {
        return false;
    }
    {
        uint64_t second = s->first + half, rest_of_it = s->sectors - half;
        bool fat = s->fat;
        s->sectors = half;
        s->kept = false;
        insert(y, second, rest_of_it, fat);
    }
    return true;
}

bool disklist_layout_remove(struct disklist_layout *y, uint32_t i) {
    if (i >= y->count || y->slice[i].locked) {
        return false;
    }
    for (uint32_t j = i; j + 1 < y->count; j++) {
        y->slice[j] = y->slice[j + 1];
    }
    y->count--;
    return true;
}

bool disklist_layout_resize(struct disklist_layout *y, uint32_t i, int64_t mib) {
    struct disklist_slice *s = &y->slice[i < y->count ? i : 0];
    uint64_t limit, smallest = SMALLEST_MIB * mib_sectors(y), want;
    if (i >= y->count || s->locked) {
        return false;
    }
    limit = (i + 1 < y->count ? y->slice[i + 1].first : y->until) - s->first;
    limit = limit / mib_sectors(y) * mib_sectors(y);
    if (mib < 0) {
        uint64_t less = (uint64_t)(-mib) * mib_sectors(y);
        want = s->sectors > less + smallest ? s->sectors - less : smallest;
    } else {
        want = s->sectors + (uint64_t)mib * mib_sectors(y);
    }
    want = want > limit ? limit : want;
    if (want == s->sectors || want < smallest) {
        return false;
    }
    s->sectors = want;
    s->kept = false;
    return true;
}

bool disklist_layout_changed(const struct disklist *l, uint32_t d, const struct disklist_layout *y) {
    struct disklist_layout now;
    disklist_layout_of(l, d, &now);
    if (now.count != y->count || now.gpt != y->gpt || (d < l->disks && strcmp(l->disk[d].table, "none") == 0)) {
        return y->count != 0 || now.count != 0;
    }
    for (uint32_t i = 0; i < y->count; i++) {
        if (!y->slice[i].kept) {
            return true;
        }
    }
    return false;
}

size_t disklist_table_line(const struct disklist_layout *y, char *out, size_t room) {
    int n = snprintf(out, room, "table %s %s", y->disk, y->gpt ? "gpt" : "dos");
    if (y->count == 0) {
        n = snprintf(out, room, "table %s none", y->disk);
    }
    for (uint32_t i = 0; i < y->count && n > 0 && (size_t)n < room; i++) {
        n += snprintf(out + n, room - (size_t)n, " %" PRIu64 "+%" PRIu64 ":%c", y->slice[i].first,
                      y->slice[i].sectors, y->slice[i].fat ? 'f' : 'x');
    }
    return n > 0 && (size_t)n < room ? (size_t)n : 0;
}

size_t disklist_format_line(const char *volume, bool fat, const char *label, char *out, size_t room) {
    int n = snprintf(out, room, "format %s %s%s%s", volume, fat ? "vfat" : "xfs",
                     label != NULL && label[0] != '\0' ? " " : "", label != NULL ? label : "");
    return n > 0 && (size_t)n < room ? (size_t)n : 0;
}

void disklist_slice_name(const struct disklist_layout *y, uint32_t i, char out[DISKLIST_NAME + 4u]) {
    size_t n = strlen(y->disk);
    bool digit_last = n != 0 && isdigit((unsigned char)y->disk[n - 1]);
    snprintf(out, DISKLIST_NAME + 4u, "%s%s%u", y->disk, digit_last ? "p" : "", i + 1u);
}

void disklist_label(const char *typed, bool fat, char *out, size_t room) {
    size_t n = 0, most = fat ? 11 : 12;
    for (; typed != NULL && *typed != '\0' && n < most && n + 1 < room; typed++) {
        if (isalnum((unsigned char)*typed) || *typed == '-' || *typed == '_') {
            out[n++] = *typed;
        }
    }
    out[n] = '\0';
}
