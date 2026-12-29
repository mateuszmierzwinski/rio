#include "plan.h"

#include <stdio.h>
#include <string.h>

static struct plan_step *next(struct plan *p, enum plan_kind kind) {
    static struct plan_step spare;
    struct plan_step *s = p->count < PLAN_STEPS ? &p->step[p->count++] : &spare;
    memset(s, 0, sizeof *s);
    s->kind = kind;
    return s;
}

static void unmount(struct plan *p, const struct disklist_part *part) {
    if (part->mounted) {
        snprintf(next(p, PLAN_UNMOUNT)->text, sizeof p->step[0].text, "%s", part->mount);
    }
}

/* The new volume put where its label, or failing that its name, says. */
static void mount(struct plan *p, const char *volume, bool fat, const char *label) {
    struct plan_step *s = next(p, PLAN_MOUNT);
    snprintf(s->text, sizeof s->text, "%s", volume);
    snprintf(s->fstype, sizeof s->fstype, "%s", fat ? "vfat" : "xfs");
    snprintf(s->at, sizeof s->at, "/volumes/%s", label[0] != '\0' ? label : volume);
}

static void format(struct plan *p, const char *volume, bool fat, const char *typed) {
    char label[16];
    disklist_label(typed, fat, label, sizeof label);
    disklist_format_line(volume, fat, label, next(p, PLAN_ASK)->text, sizeof p->step[0].text);
}

bool plan_mount_or_unmount(const struct disklist *l, uint32_t p, struct plan *out) {
    char clean[16];
    memset(out, 0, sizeof *out);
    if (p >= l->parts) {
        return false;
    }
    if (l->part[p].mounted) {
        unmount(out, &l->part[p]);
        return true;
    }
    disklist_label(l->part[p].label, strcmp(l->part[p].fstype, "vfat") == 0, clean, sizeof clean);
    mount(out, l->part[p].name, strcmp(l->part[p].fstype, "vfat") == 0, clean);
    return true;
}

bool plan_erase_volume(const struct disklist *l, uint32_t p, bool fat, const char *label, struct plan *out) {
    char clean[16];
    memset(out, 0, sizeof *out);
    if (p >= l->parts || l->part[p].guarded) {
        return false;
    }
    disklist_label(label, fat, clean, sizeof clean);
    unmount(out, &l->part[p]);
    format(out, l->part[p].name, fat, clean);
    mount(out, l->part[p].name, fat, clean);
    return true;
}

bool plan_erase_disk(const struct disklist *l, uint32_t d, bool gpt, bool fat, const char *label, struct plan *out) {
    struct disklist_layout y;
    char first[DISKLIST_NAME + 4], clean[16];
    memset(out, 0, sizeof *out);
    for (uint32_t p = 0; d < l->disks && p < l->parts; p++) {
        if (strcmp(l->part[p].disk, l->disk[d].name) != 0) {
            continue;
        }
        if (l->part[p].guarded) {
            out->count = 0;
            return false;
        }
        unmount(out, &l->part[p]);
    }
    if (d >= l->disks) {
        return false;
    }
    disklist_layout_of(l, d, &y);
    snprintf(next(out, PLAN_ASK)->text, sizeof out->step[0].text, "table %s %s", l->disk[d].name, gpt ? "gpt" : "dos");
    disklist_slice_name(&y, 0, first);
    disklist_label(label, fat, clean, sizeof clean);
    format(out, first, fat, clean);
    mount(out, first, fat, clean);
    return out->count < PLAN_STEPS;
}

bool plan_layout(const struct disklist_layout *y, struct plan *out) {
    memset(out, 0, sizeof *out);
    if (disklist_table_line(y, next(out, PLAN_ASK)->text, sizeof out->step[0].text) == 0) {
        out->count = 0;
        return false;
    }
    for (uint32_t i = 0; i < y->count; i++) {
        char name[DISKLIST_NAME + 4];
        if (!y->slice[i].kept) {
            disklist_slice_name(y, i, name);
            format(out, name, y->slice[i].fat, y->slice[i].label);
        }
    }
    return out->count < PLAN_STEPS;
}

void plan_say(const struct plan_step *s, char *out, size_t room) {
    if (s->kind == PLAN_UNMOUNT) {
        snprintf(out, room, "Unmounting %s…", s->text);
    } else if (s->kind == PLAN_MOUNT) {
        snprintf(out, room, "Mounting %s…", s->text);
    } else if (strncmp(s->text, "format ", 7) == 0) {
        snprintf(out, room, "Formatting %.*s…", (int)strcspn(s->text + 7, " "), s->text + 7);
    } else {
        snprintf(out, room, "Writing the partition table…");
    }
}

bool plan_mounted_at(const char *proc_disks, const char *name, char *at, size_t room) {
    char part[32], flags[64], place[96];
    for (const char *line = proc_disks; line != NULL && *line != '\0'; line = strchr(line, '\n') != NULL ? strchr(line, '\n') + 1 : NULL) {
        if (sscanf(line, "part %31s %*s %*s %*s %*s %63s %95s", part, flags, place) == 3 && strcmp(part, name) == 0) {
            bool fits = strstr(flags, "mounted") != NULL && place[0] == '/' && strlen(place) < room;
            if (fits) {
                snprintf(at, room, "%s", place);
            }
            return fits;
        }
    }
    return false;
}
