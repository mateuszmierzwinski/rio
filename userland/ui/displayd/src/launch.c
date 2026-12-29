#include "look.h"
#include "launch.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define ICON_X 70 /* the icons' centre line, as desktop_icons draws them */

static const struct launch_entry desktop[] = {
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

const struct launch_entry *launch_desktop(uint32_t *count) {
    *count = sizeof desktop / sizeof desktop[0];
    return desktop;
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
