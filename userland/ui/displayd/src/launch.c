#include "look.h"
#include "launch.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define ICON_X 70 /* the icons' centre line, as desktop_icons draws them */

static const struct launch_entry fixed_desktop[] = {
    {.icon = ICON_DRIVE, .label = "ROOT", .argv = {"/usr/bin/rio-files", "/", NULL}},
    {.icon = ICON_DRIVE, .label = "BOOT", .argv = {"/usr/bin/rio-files", "/boot", NULL}},
    {.icon = ICON_DISKS, .label = "Disks", .argv = {"/usr/bin/rio-files", "/volumes", NULL}},
    {.icon = ICON_HOME, .label = "Home", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_TRASH, .label = "Trash", .argv = {NULL}},
};

static const struct launch_entry menu[] = {
    {.icon = ICON_TERMINAL, .label = "Terminal", .argv = {"/usr/bin/rio-terminal", NULL}},
    {.icon = ICON_TRACKER, .label = "Files", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_BROWSER, .label = "Firefox", .argv = {"/opt/rio/firefox/rio-firefox", NULL}},
};

static const struct launch_entry accessories[] = {
    {.icon = ICON_TERMINAL, .label = "Terminal", .argv = {"/usr/bin/rio-terminal", NULL}},
    {.icon = ICON_TRACKER, .label = "Files", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_APP, .label = "GTK Demo", .argv = {"/usr/bin/gtk3-demo", NULL}},
    {.icon = ICON_APP, .label = "GTK Widget Factory", .argv = {"/usr/bin/gtk3-widget-factory", NULL}},
};

static const struct launch_entry graphics[] = {
    {.icon = ICON_MONITOR, .label = "Gears", .argv = {"/usr/bin/rio-gears", "-window", "-seconds", "0", NULL}},
    {.icon = ICON_MONITOR, .label = "Teapot", .argv = {"/usr/bin/rio-teapot", "-window", "-seconds", "0", NULL}},
};

static const struct launch_entry system_programs[] = {
    {.icon = ICON_PREFERENCES, .label = "System Settings", .argv = {"/usr/bin/rio-settings", NULL}},
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", NULL}},
    {.icon = ICON_MEDIA, .label = "Volume", .argv = {"/usr/bin/rio-settings", "mixer", NULL}},
    {.icon = ICON_DISKS, .label = "Disks", .argv = {"/usr/bin/rio-files", "/volumes", NULL}},
    {.icon = ICON_DRIVE, .label = "Disk Utility", .argv = {"/usr/bin/rio-disks", NULL}},
};

struct category {
    const char *name;
    enum icon icon;
    const struct launch_entry *entries;
    uint32_t count;
};

static const struct category categories[LAUNCH_CATEGORIES] = {
    [LAUNCH_ACCESSORIES] = {"Accessories", ICON_FOLDER, accessories, sizeof accessories / sizeof accessories[0]},
    [LAUNCH_GRAPHICS] = {"Graphics", ICON_MONITOR, graphics, sizeof graphics / sizeof graphics[0]},
    [LAUNCH_SYSTEM] = {"System", ICON_MEMORY, system_programs, sizeof system_programs / sizeof system_programs[0]},
};

/* What the machine itself does: a row of icons at the Menu's foot, each
 * named under it (Matt, 2026-12-23). */
static const struct launch_entry power[] = {
    {.icon = ICON_SLEEP, .label = "Hibernate", .argv = {"/sbin/hibernate", NULL}, .hibernates = true},
    {.icon = ICON_RESTART, .label = "Restart", .argv = {"/sbin/reboot", NULL}},
    {.icon = ICON_POWER, .label = "Shut down", .argv = {"/sbin/reboot", "-poweroff", NULL}},
};

/* The mixer: System Settings' volumes alone, in a small window. */
static const struct launch_entry mixer = {.icon = ICON_MEDIA, .label = "Volume", .argv = {"/usr/bin/rio-settings", "mixer", NULL}};

/* The task manager on the tab that goes with each of the panel's meters, in
 * the meters' order (sysmeter: CPU, RAM, Net, Temp). */
static const struct launch_entry tasks[] = {
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", "performance", NULL}},
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", "memory", NULL}},
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", "networking", NULL}},
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", "temperatures", NULL}},
};

const struct launch_entry *launch_task_manager(int32_t meter) {
    return meter >= 0 && meter < (int32_t)(sizeof tasks / sizeof tasks[0]) ? &tasks[meter] : NULL;
}

const struct launch_entry *launch_mixer(void) {
    return &mixer;
}

const struct launch_entry *launch_power(uint32_t *count) {
    *count = sizeof power / sizeof power[0];
    return power;
}

#define FIXED (sizeof fixed_desktop / sizeof fixed_desktop[0])

/* The disks that are not formatted, as last taken: their names, and what
 * each one's icon is called. */
static char blank_name[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME];
static char blank_label[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME + 16u];
static uint32_t blanks;

/* The volumes of disks that may be pulled out, as last taken. */
static struct launch_volume volume[LAUNCH_VOLUMES];
static uint32_t volumes;

const struct launch_entry *launch_desktop(uint32_t *count) {
    static struct launch_entry desktop[FIXED + LAUNCH_VOLUMES + LAUNCH_UNFORMATTED];
    memcpy(desktop, fixed_desktop, sizeof fixed_desktop);
    for (uint32_t i = 0; i < volumes; i++) {
        desktop[FIXED + i] = (struct launch_entry){
            .icon = ICON_DRIVE, .label = volume[i].label, .argv = {"/usr/bin/rio-files", volume[i].at, NULL}};
    }
    for (uint32_t i = 0; i < blanks; i++) {
        desktop[FIXED + volumes + i] = (struct launch_entry){
            .icon = ICON_BLANK_DISK, .label = blank_label[i],
            .argv = {"/usr/bin/rio-disks", "-format", blank_name[i], NULL}};
    }
    *count = (uint32_t)FIXED + volumes + blanks;
    return desktop;
}

static const char *next_line(const char *line) {
    const char *end = strchr(line, '\n');
    return end != NULL ? end + 1 : NULL;
}

/* Whether the list calls disk `name` one that may be pulled out. */
static bool is_removable(const char *proc_disks, const char *name) {
    char disk[32], role[16];
    for (const char *line = proc_disks; line != NULL && *line != '\0'; line = next_line(line)) {
        if (sscanf(line, "disk %31s %*s %*s %*s %*s %15s", disk, role) == 2 && strcmp(disk, name) == 0) {
            return strcmp(role, "removable") == 0;
        }
    }
    return false;
}

uint32_t launch_removable(const char *proc_disks, struct launch_volume out[LAUNCH_VOLUMES]) {
    char name[24], on[32], flags[64], at[64], label[24];
    uint32_t n = 0;
    for (const char *line = proc_disks; line != NULL && *line != '\0' && n < LAUNCH_VOLUMES; line = next_line(line)) {
        label[0] = '\0';
        if (sscanf(line, "part %23s %31s %*s %*s %*s %63s %63s %23[^\n]", name, on, flags, at, label) < 4 ||
            strstr(flags, "mounted") == NULL || strlen(on) >= LAUNCH_DISK_NAME || !is_removable(proc_disks, on)) {
            continue;
        }
        snprintf(out[n].disk, sizeof out[n].disk, "%s", on);
        snprintf(out[n].at, sizeof out[n].at, "%s", at);
        snprintf(out[n].label, sizeof out[n].label, "%s", label[0] != '\0' && strcmp(label, "-") != 0 ? label : name);
        n++;
    }
    return n;
}

bool launch_take_removable(const struct launch_volume *v, uint32_t count) {
    uint32_t n = count < LAUNCH_VOLUMES ? count : LAUNCH_VOLUMES;
    bool same = n == volumes && (n == 0 || memcmp(v, volume, n * sizeof volume[0]) == 0);
    memset(volume, 0, sizeof volume);
    if (n != 0) {
        memcpy(volume, v, n * sizeof volume[0]);
    }
    volumes = n;
    return !same;
}

uint32_t launch_icon_menu(uint32_t icon, struct launch_entry out[LAUNCH_ICON_MENU]) {
    uint32_t count = 0, n = 0;
    const struct launch_entry *desktop = launch_desktop(&count);
    if (icon >= count || desktop[icon].argv[0] == NULL) {
        return 0;
    }
    out[n] = desktop[icon];
    out[n++].label = "Open";
    if (icon >= FIXED && icon < FIXED + volumes) {
        out[n++] = (struct launch_entry){.icon = ICON_DRIVE, .label = "Safely remove",
                                         .argv = {"/usr/bin/rio-disks", "-eject", volume[icon - FIXED].disk, NULL}};
    }
    return n;
}

bool launch_pulled(const char *proc_diskctl, uint32_t *count, char model[LAUNCH_MODEL]) {
    const char *line = strstr(proc_diskctl, "pulled-in-use ");
    model[0] = '\0';
    return line != NULL && (line == proc_diskctl || line[-1] == '\n') &&
           sscanf(line, "pulled-in-use %u %47[^\n]", count, model) >= 1;
}

const struct launch_entry *launch_pulled_warning(const char *model) {
    static char kept[LAUNCH_MODEL];
    static struct launch_entry warning = {.icon = ICON_DRIVE, .label = "Disk Utility",
                                          .argv = {"/usr/bin/rio-disks", "-pulled", kept, NULL}};
    snprintf(kept, sizeof kept, "%s", model[0] != '\0' && strcmp(model, "-") != 0 ? model : "A disk");
    return &warning;
}

uint32_t launch_desktop_fixed(void) {
    return (uint32_t)FIXED;
}

/* Whether the list has a volume on `disk` that can be read or is in use. */
static bool holds_something(const char *proc_disks, const char *disk) {
    char name[32], on[32], kind[16], flags[64];
    for (const char *line = proc_disks; line != NULL && *line != '\0'; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL) {
        if (sscanf(line, "part %31s %31s %*s %*s %15s %63s", name, on, kind, flags) == 4 && strcmp(on, disk) == 0 &&
            (strcmp(kind, "unknown") != 0 || strstr(flags, "mounted") != NULL)) {
            return true;
        }
    }
    return false;
}

uint32_t launch_unformatted(const char *proc_disks, char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME]) {
    char name[32], role[16];
    uint32_t n = 0;
    for (const char *line = proc_disks; line != NULL && *line != '\0' && n < LAUNCH_UNFORMATTED;
         line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL) {
        if (sscanf(line, "disk %31s %*s %*s %*s %*s %15s", name, role) == 2 && strcmp(role, "system") != 0 &&
            strlen(name) < LAUNCH_DISK_NAME && !holds_something(proc_disks, name)) {
            snprintf(names[n++], LAUNCH_DISK_NAME, "%s", name);
        }
    }
    return n;
}

bool launch_take_unformatted(char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME], uint32_t count) {
    bool same = count == blanks;
    for (uint32_t i = 0; same && i < count; i++) {
        same = strcmp(names[i], blank_name[i]) == 0;
    }
    blanks = count < LAUNCH_UNFORMATTED ? count : LAUNCH_UNFORMATTED;
    for (uint32_t i = 0; i < blanks; i++) {
        snprintf(blank_name[i], sizeof blank_name[i], "%s", names[i]);
        snprintf(blank_label[i], sizeof blank_label[i], "Unformatted (%s)", names[i]);
    }
    return !same;
}

const struct launch_entry *launch_menu(uint32_t *count) {
    *count = sizeof menu / sizeof menu[0];
    return menu;
}

static bool is_category(enum launch_category c) {
    return (int)c >= 0 && c < LAUNCH_CATEGORIES;
}

const char *launch_category_name(enum launch_category c) {
    return is_category(c) ? categories[c].name : "";
}

enum icon launch_category_icon(enum launch_category c) {
    return is_category(c) ? categories[c].icon : ICON_NONE;
}

const struct launch_entry *launch_category(enum launch_category c, uint32_t *count) {
    *count = is_category(c) ? categories[c].count : 0u;
    return is_category(c) ? categories[c].entries : NULL;
}

bool launch_refusal(const char *proc_hibernate, char *out) {
    const char *result = strstr(proc_hibernate, "result: "), *state = strstr(proc_hibernate, "state: ");
    int code = 0, n = 0;
    if (result == NULL || state == NULL || sscanf(result, "result: %d", &code) != 1 || code == 0) {
        return false;
    }
    state += strlen("state: ");
    while (state[n] != '\0' && state[n] != '\n' && n < 60) {
        n++;
    }
    snprintf(out, LAUNCH_NOTICE, "Cannot hibernate: %.*s", n, state);
    return true;
}

/* The icon of the entry among `e` whose name `title` begins with, when it has one of its own. */
static enum icon icon_among(const struct launch_entry *e, uint32_t count, const char *title) {
    for (uint32_t i = 0; i < count; i++) {
        if (e[i].icon != ICON_APP && strncmp(title, e[i].label, strlen(e[i].label)) == 0) {
            return e[i].icon;
        }
    }
    return ICON_APP;
}

enum icon launch_icon_for(const char *title) {
    enum icon found = title != NULL ? icon_among(menu, sizeof menu / sizeof menu[0], title) : ICON_APP;
    for (uint32_t c = 0; title != NULL && found == ICON_APP && c < LAUNCH_CATEGORIES; c++) {
        found = icon_among(categories[c].entries, categories[c].count, title);
    }
    return found;
}

struct canvas_rect launch_icon_box(int32_t height, uint32_t i) {
    int32_t step = height * 140 / 1080, size = height * 64 / 1080;
    return (struct canvas_rect){ICON_X - size / 2 - 14, 40 + (int32_t)i * step, size + 28, size + 32};
}

int32_t launch_icon_at(int32_t height, int32_t x, int32_t y) {
    uint32_t n = 0;
    (void)launch_desktop(&n);
    for (uint32_t i = 0; i < n; i++) {
        struct canvas_rect b = launch_icon_box(height, i);
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            return (int32_t)i;
        }
    }
    return -1;
}
