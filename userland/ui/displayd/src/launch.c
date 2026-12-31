#include "look.h"
#include "launch.h"

#include "deskgrid.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ICON_X 70 /* the icons' centre line, as desktop_icons draws them */

static const struct launch_entry fixed_desktop[] = {
    {.icon = ICON_DRIVE, .label = "ROOT", .argv = {"/usr/bin/rio-files", "/", NULL}},
    {.icon = ICON_DRIVE, .label = "BOOT", .argv = {"/usr/bin/rio-files", "/boot", NULL}},
    {.icon = ICON_DISKS, .label = "Disks", .argv = {"/usr/bin/rio-files", "/volumes", NULL}},
    {.icon = ICON_HOME, .label = "Home", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_TRASH, .label = "Trash", .argv = {NULL}},
};

static const struct launch_entry fixed_menu[] = {
    {.icon = ICON_TERMINAL, .label = "Terminal", .argv = {"/usr/bin/rio-terminal", NULL}},
    {.icon = ICON_TRACKER, .label = "Files", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_FIREFOX, .label = "Firefox", .argv = {"/opt/rio/firefox/rio-firefox", NULL}},
};

/* Matt, 2026-12-28: "Tools - we need some classic apps" (plans E5.1, E5.2, E4.12). */
static const struct launch_entry accessories[] = {
    {.icon = ICON_APP, .label = "Calculator", .argv = {"/usr/bin/rio-calc", NULL}},
    {.icon = ICON_TEXT, .label = "Notepad", .argv = {"/usr/bin/rio-edit", NULL}},
    {.icon = ICON_TERMINAL, .label = "Terminal", .argv = {"/usr/bin/rio-terminal", NULL}},
    {.icon = ICON_TRACKER, .label = "Files", .argv = {"/usr/bin/rio-files", "/root", NULL}},
    {.icon = ICON_APP, .label = "Archives", .argv = {"/usr/bin/rio-archive", NULL}},
    {.icon = ICON_APP, .label = "Typing Tutor", .argv = {"/usr/bin/rio-typing", NULL}},
    {.icon = ICON_APP, .label = "Logo", .argv = {"/usr/bin/rio-logo", NULL}},
    {.icon = ICON_MEMORY, .label = "GPIO Manager", .argv = {"/usr/bin/rio-gpio", NULL}},
    {.icon = ICON_APP, .label = "GTK Demo", .argv = {"/usr/bin/gtk3-demo", NULL}},
    {.icon = ICON_APP, .label = "GTK Widget Factory", .argv = {"/usr/bin/gtk3-widget-factory", NULL}},
};

static const struct launch_entry graphics[] = {
    {.icon = ICON_APP, .label = "Image Editor", .argv = {"/usr/bin/rio-image", NULL}},
    {.icon = ICON_APP, .label = "Paint", .argv = {"/usr/bin/rio-paint", NULL}},
    {.icon = ICON_MONITOR, .label = "Pictures", .argv = {"/usr/bin/rio-pictures", NULL}},
    {.icon = ICON_APP, .label = "Screenshot", .argv = {"/usr/bin/rio-shot", NULL}},
    {.icon = ICON_MONITOR, .label = "Gears", .argv = {"/usr/bin/rio-gears", "-window", "-seconds", "0", NULL}},
    {.icon = ICON_MONITOR, .label = "Teapot", .argv = {"/usr/bin/rio-teapot", "-window", "-seconds", "0", NULL}},
};

/* Matt, 2026-12-29: "VLC is not is menu. Add multimedia apps there". VLC
 * started with no film asks for one with Files' chooser. */
static const struct launch_entry multimedia[] = {
    {.icon = ICON_VLC, .label = "VLC", .argv = {"/usr/bin/rio-vlc", NULL}},
    {.icon = ICON_MEDIA, .label = "Sound Recorder", .argv = {"/usr/bin/rio-recorder", NULL}},
    {.icon = ICON_MEDIA, .label = "WebCam", .argv = {"/usr/bin/rio-webcam", NULL}},
    {.icon = ICON_MEDIA, .label = "Mixer", .argv = {"/usr/bin/rio-mixer", NULL}},
    {.icon = ICON_MEDIA, .label = "Music", .argv = {"/usr/bin/rio-music", NULL}},
    {.icon = ICON_MEDIA, .label = "Volume", .argv = {"/usr/bin/rio-settings", "mixer", NULL}},
};

/* RIO's own games, each in its genre under its own name (plan E5.9). */
static const struct launch_entry games[] = {
    {.icon = ICON_APP, .label = "Crownhop", .argv = {"/usr/bin/rio-crownhop", NULL}},
    {.icon = ICON_APP, .label = "Flipside", .argv = {"/usr/bin/rio-flipside", NULL}},
    {.icon = ICON_APP, .label = "Kulki", .argv = {"/usr/bin/rio-kulki", NULL}},
    {.icon = ICON_APP, .label = "Leafleap", .argv = {"/usr/bin/rio-leafleap", NULL}},
    {.icon = ICON_APP, .label = "Quokka Fields", .argv = {"/usr/bin/rio-fields", NULL}},
    {.icon = ICON_APP, .label = "Risky Birds", .argv = {"/usr/bin/rio-riskybirds", NULL}},
};

static const struct launch_entry system_programs[] = {
    {.icon = ICON_PREFERENCES, .label = "System Settings", .argv = {"/usr/bin/rio-settings", NULL}},
    {.icon = ICON_MEMORY, .label = "Task Manager", .argv = {"/usr/bin/rio-tasks", NULL}},
    {.icon = ICON_DISKS, .label = "Disks", .argv = {"/usr/bin/rio-files", "/volumes", NULL}},
    {.icon = ICON_DRIVE, .label = "Disk Utility", .argv = {"/usr/bin/rio-disks", NULL}},
};

/* A list of the Menu: its own programs, or a submenu's. */
struct list {
    char name[LAUNCH_FOLDER_NAME];
    enum icon icon;
    struct launch_entry row[LAUNCH_SUBMENU_ROWS];
    uint32_t count;
};

#define COUNT(a) ((uint32_t)(sizeof(a) / sizeof(a)[0]))

_Static_assert(COUNT(fixed_menu) <= LAUNCH_OWN_ROWS && COUNT(accessories) <= LAUNCH_SUBMENU_ROWS, "RIO's own rows fit");

/* The Menu as it stands: RIO's lists with the Menu folder's shortcuts put
 * in. `kept` is what the entries made of shortcuts point into. */
static struct list own, submenu[LAUNCH_SUBMENUS];
static uint32_t submenus;
static struct launch_shortcut kept[LAUNCH_SHORTCUTS];
static char kept_parts[LAUNCH_SHORTCUTS][SHORTCUT_ARGUMENTS];
static uint32_t kept_count;
static bool built;

static void fill(struct list *l, const char *name, enum icon icon, const struct launch_entry *e, uint32_t count) {
    memset(l, 0, sizeof *l);
    snprintf(l->name, sizeof l->name, "%.*s", (int)sizeof l->name - 1, name);
    l->icon = icon;
    l->count = count < LAUNCH_SUBMENU_ROWS ? count : LAUNCH_SUBMENU_ROWS;
    if (l->count != 0) {
        memcpy(l->row, e, l->count * sizeof e[0]);
    }
}

static void the_lists_rio_brings(void) {
    fill(&own, "", ICON_NONE, fixed_menu, COUNT(fixed_menu));
    fill(&submenu[LAUNCH_ACCESSORIES], "Accessories", ICON_FOLDER, accessories, COUNT(accessories));
    fill(&submenu[LAUNCH_GAMES], "Games", ICON_APP, games, COUNT(games));
    fill(&submenu[LAUNCH_GRAPHICS], "Graphics", ICON_MONITOR, graphics, COUNT(graphics));
    fill(&submenu[LAUNCH_MULTIMEDIA], "Multimedia", ICON_MEDIA, multimedia, COUNT(multimedia));
    fill(&submenu[LAUNCH_SYSTEM], "System", ICON_MEMORY, system_programs, COUNT(system_programs));
    submenus = LAUNCH_CATEGORIES;
}

/* The list a shortcut in `folder` goes into: the Menu's own for "", the
 * submenu of that name, a new one while there is room; else NULL. */
static struct list *list_called(const char *folder) {
    if (folder[0] == '\0') {
        return &own;
    }
    for (uint32_t i = 0; i < submenus; i++) {
        if (strcasecmp(submenu[i].name, folder) == 0) {
            return &submenu[i];
        }
    }
    if (submenus == LAUNCH_SUBMENUS) {
        return NULL;
    }
    fill(&submenu[submenus], folder, ICON_FOLDER, NULL, 0);
    return &submenu[submenus++];
}

/* `e` in the list: in place of the row called the same, else after the
 * last while fewer than `room` are there. */
static void put(struct list *l, uint32_t room, struct launch_entry e) {
    for (uint32_t i = 0; i < l->count; i++) {
        if (strcasecmp(l->row[i].label, e.label) == 0) {
            l->row[i] = e;
            return;
        }
    }
    if (l->count < room) {
        l->row[l->count++] = e;
    }
}

/* What a shortcut starts, under its name and icon; `parts` is where its
 * arguments are kept apart. */
static struct launch_entry entry_of(const struct shortcut *s, char *parts) {
    struct launch_entry e = {.icon = icon_named(s->icon), .label = s->name};
    (void)shortcut_argv(s, parts, e.argv);
    return e;
}

static void build_the_menu(void) {
    the_lists_rio_brings();
    for (uint32_t i = 0; i < kept_count; i++) {
        struct list *l = list_called(kept[i].folder);
        if (l != NULL && kept[i].s.target[0] != '\0') {
            put(l, l == &own ? LAUNCH_OWN_ROWS : LAUNCH_SUBMENU_ROWS, entry_of(&kept[i].s, kept_parts[i]));
        }
    }
    built = true;
}

bool launch_take_shortcuts(const struct launch_shortcut *s, uint32_t count) {
    uint32_t n = count < LAUNCH_SHORTCUTS ? count : LAUNCH_SHORTCUTS;
    bool same = built && n == kept_count && (n == 0 || memcmp(s, kept, n * sizeof kept[0]) == 0);
    if (same) {
        return false;
    }
    memset(kept, 0, sizeof kept);
    if (n != 0) {
        memcpy(kept, s, n * sizeof kept[0]);
    }
    kept_count = n;
    build_the_menu();
    return true;
}

uint32_t launch_categories(void) {
    if (!built) {
        build_the_menu();
    }
    return submenus;
}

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

const struct launch_entry *launch_sound_settings(void) {
    static const struct launch_entry sound = {.icon = ICON_PREFERENCES, .label = "Sound", .argv = {"/usr/bin/rio-settings", "Sound", NULL}};
    return &sound;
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

/* The desktop folder's entries, as last taken, and each one's path. */
static struct launch_file file[LAUNCH_FILES];
static char file_path[LAUNCH_FILES][sizeof LAUNCH_DESKTOP_DIR + LAUNCH_FILE_NAME + 2u];
static uint32_t files;

#define ICONS (FIXED + LAUNCH_VOLUMES + LAUNCH_UNFORMATTED + LAUNCH_FILES)

static char file_parts[LAUNCH_FILES][SHORTCUT_ARGUMENTS];

static struct launch_entry file_entry(uint32_t i) {
    if (file[i].s.target[0] != '\0') {
        return entry_of(&file[i].s, file_parts[i]);
    }
    if (file[i].dir) {
        return (struct launch_entry){.icon = ICON_FOLDER, .label = file[i].name, .argv = {"/usr/bin/rio-files", file_path[i], NULL}};
    }
    return (struct launch_entry){.icon = ICON_TEXT, .label = file[i].name,
                                 .argv = {"/usr/bin/rio-terminal", "-e", "/bin/nano", file_path[i], NULL}};
}

/* A removable volume's icon: Files on it where it is mounted; while it is
 * not, Disk Utility's -open, which mounts it and then starts Files there. */
static struct launch_entry volume_entry(uint32_t i) {
    if (volume[i].at[0] != '\0') {
        return (struct launch_entry){.icon = ICON_DRIVE, .label = volume[i].label, .argv = {"/usr/bin/rio-files", volume[i].at, NULL}};
    }
    return (struct launch_entry){.icon = ICON_DRIVE, .label = volume[i].label, .argv = {"/usr/bin/rio-disks", "-open", volume[i].name, NULL}};
}

const struct launch_entry *launch_desktop(uint32_t *count) {
    static struct launch_entry desktop[ICONS];
    memcpy(desktop, fixed_desktop, sizeof fixed_desktop);
    for (uint32_t i = 0; i < volumes; i++) {
        desktop[FIXED + i] = volume_entry(i);
    }
    for (uint32_t i = 0; i < blanks; i++) {
        desktop[FIXED + volumes + i] = (struct launch_entry){
            .icon = ICON_BLANK_DISK, .label = blank_label[i],
            .argv = {"/usr/bin/rio-disks", "-format", blank_name[i], NULL}};
    }
    for (uint32_t i = 0; i < files; i++) {
        desktop[FIXED + volumes + blanks + i] = file_entry(i);
    }
    *count = (uint32_t)FIXED + volumes + blanks + files;
    return desktop;
}

/* ── where they stand ──────────────────────────────────────────────────── */

#define CELL_W 110 /* a column's width: an icon and its name */

static struct deskgrid grid = {.cols = 1, .rows = 6};
static int32_t screen_height = 720;
static char icon_key[ICONS][DESKGRID_KEY];

static int32_t row_step(void) {
    return screen_height * 140 / 1080;
}

/* The key icon `i` is known by to the grid: a fixed one's name, a volume's
 * or a file's with what it is before it (a file called ROOT is not ROOT). */
static void key_of(uint32_t i, const struct launch_entry *e, char *out) {
    uint32_t first_file = (uint32_t)FIXED + volumes + blanks;
    const char *what = i < FIXED ? "" : (i < FIXED + volumes ? "vol:" : (i < first_file ? "blank:" : "file:"));
    snprintf(out, DESKGRID_KEY, "%s%s", what, i < first_file ? e->label : file[i - first_file].name); /* two shortcuts may be called the same; two files are not */
}

/* The grid told which icons are there now. */
static void regrid(void) {
    const char *key[ICONS];
    uint32_t n = 0;
    const struct launch_entry *e = launch_desktop(&n);
    for (uint32_t i = 0; i < n; i++) {
        key_of(i, &e[i], icon_key[i]);
        key[i] = icon_key[i];
    }
    deskgrid_set(&grid, key, n);
}

void launch_screen(int32_t width, int32_t height) {
    screen_height = height > 0 ? height : screen_height;
    deskgrid_size(&grid, (width - 20) / CELL_W, (screen_height - 60) / row_step());
    regrid();
}

bool launch_take_files(const struct launch_file *f, uint32_t count) {
    uint32_t n = count < LAUNCH_FILES ? count : LAUNCH_FILES;
    bool same = n == files && (n == 0 || memcmp(f, file, n * sizeof file[0]) == 0);
    memset(file, 0, sizeof file);
    for (uint32_t i = 0; i < n; i++) {
        file[i] = f[i];
        snprintf(file_path[i], sizeof file_path[i], "%s/%s", LAUNCH_DESKTOP_DIR, f[i].name);
    }
    files = n;
    if (!same) {
        regrid();
    }
    return !same;
}

bool launch_icon_drop(uint32_t i, int32_t x, int32_t y) {
    uint32_t n = 0;
    (void)launch_desktop(&n);
    return i < n && deskgrid_move(&grid, icon_key[i], (x - 15) / CELL_W, (y - 40) / row_step());
}

/* ── sorting ───────────────────────────────────────────────────────────── */

static enum launch_sort sorting;

static const char *ending(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot != NULL && dot != name ? dot : "";
}

static int by_name(const struct launch_file *a, const struct launch_file *b) {
    return strcasecmp(a->name, b->name);
}

/* Two of the desktop's own files in the order `sorting` asks. */
static int in_order(const void *pa, const void *pb) {
    const struct launch_file *a = &file[*(const uint32_t *)pa], *b = &file[*(const uint32_t *)pb];
    int first = 0;
    if (sorting == LAUNCH_SORT_TYPE) {
        first = a->dir != b->dir ? (a->dir ? -1 : 1) : strcasecmp(ending(a->name), ending(b->name));
    } else if (sorting == LAUNCH_SORT_DATE) {
        first = a->modified > b->modified ? -1 : (a->modified < b->modified ? 1 : 0);
    }
    return first != 0 ? first : by_name(a, b);
}

void launch_icons_pack(enum launch_sort by) {
    const char *key[ICONS];
    uint32_t order[LAUNCH_FILES], n = 0, first_file = (uint32_t)FIXED + volumes + blanks;
    if (by == LAUNCH_SORT_NONE) {
        deskgrid_pack(&grid, key, deskgrid_standing(&grid, key, ICONS));
        return;
    }
    for (uint32_t i = 0; i < first_file; i++) {
        key[n++] = icon_key[i];
    }
    for (uint32_t i = 0; i < files; i++) {
        order[i] = i;
    }
    sorting = by;
    qsort(order, files, sizeof order[0], in_order);
    for (uint32_t i = 0; i < files; i++) {
        key[n++] = icon_key[first_file + order[i]];
    }
    deskgrid_pack(&grid, key, n);
}

uint32_t launch_places_text(char *out, uint32_t room) {
    return deskgrid_text(&grid, out, room);
}

void launch_places_take(const char *text) {
    deskgrid_take(&grid, text);
    regrid();
}

/* ── the bare desktop's menu ───────────────────────────────────────────── */

static const struct launch_entry desktop_menu[] = {
    {.icon = ICON_FOLDER, .label = "New folder", .argv = {"/usr/bin/rio-files", "-new", "folder", LAUNCH_DESKTOP_DIR, NULL}},
    {.icon = ICON_TEXT, .label = "New file", .argv = {"sub:new", NULL}},
    {.icon = ICON_TRACKER, .label = "Paste", .argv = {"/usr/bin/rio-files", "-paste", LAUNCH_DESKTOP_DIR, NULL}},
    {.icon = ICON_APP, .label = "Align icons", .argv = {"desk:align", NULL}},
    {.icon = ICON_APP, .label = "Sort by", .argv = {"sub:sort", NULL}},
    {.icon = ICON_PREFERENCES, .label = "Properties", .argv = {"/usr/bin/rio-settings", "desktop", NULL}},
};

static const struct launch_entry new_menu[] = {
    {.icon = ICON_TEXT, .label = "Text file", .argv = {"/usr/bin/rio-files", "-new", "text", LAUNCH_DESKTOP_DIR, NULL}},
    {.icon = ICON_APP, .label = "Shortcut", .argv = {"/usr/bin/rio-files", "-new", "shortcut", LAUNCH_DESKTOP_DIR, NULL}},
};

static const struct launch_entry sort_menu[] = {
    {.icon = ICON_APP, .label = "Name", .argv = {"desk:sort-name", NULL}},
    {.icon = ICON_APP, .label = "Type", .argv = {"desk:sort-type", NULL}},
    {.icon = ICON_APP, .label = "Date", .argv = {"desk:sort-date", NULL}},
};

const struct launch_entry *launch_desktop_menu(uint32_t *count) {
    *count = sizeof desktop_menu / sizeof desktop_menu[0];
    return desktop_menu;
}

const struct launch_entry *launch_submenu(const char *name, uint32_t *count) {
    bool is_new = name != NULL && strcmp(name, "sub:new") == 0, is_sort = name != NULL && strcmp(name, "sub:sort") == 0;
    *count = is_new ? sizeof new_menu / sizeof new_menu[0] : (is_sort ? sizeof sort_menu / sizeof sort_menu[0] : 0u);
    return is_new ? new_menu : (is_sort ? sort_menu : NULL);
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
    char name[24], on[32], kind[16], flags[64], at[64], label[24];
    uint32_t n = 0;
    for (const char *line = proc_disks; line != NULL && *line != '\0' && n < LAUNCH_VOLUMES; line = next_line(line)) {
        bool mounted;
        label[0] = '\0';
        if (sscanf(line, "part %23s %31s %*s %*s %15s %63s %63s %23[^\n]", name, on, kind, flags, at, label) < 5 ||
            strlen(on) >= LAUNCH_DISK_NAME || !is_removable(proc_disks, on)) {
            continue;
        }
        mounted = strstr(flags, "mounted") != NULL;
        if (!mounted && strcmp(kind, "unknown") == 0) {
            continue; /* nothing that can be opened */
        }
        memset(&out[n], 0, sizeof out[n]); /* whole, so that two takes of the same list compare equal */
        snprintf(out[n].disk, sizeof out[n].disk, "%s", on);
        snprintf(out[n].name, sizeof out[n].name, "%s", name);
        snprintf(out[n].at, sizeof out[n].at, "%s", mounted ? at : "");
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
    if (!same) {
        regrid();
    }
    return !same;
}

uint32_t launch_icon_menu(uint32_t icon, struct launch_entry out[LAUNCH_ICON_MENU]) {
    uint32_t count = 0, n = 0, first_file = (uint32_t)FIXED + volumes + blanks;
    const struct launch_entry *desktop = launch_desktop(&count);
    const char *place = NULL;
    if (icon >= count || desktop[icon].argv[0] == NULL) {
        return 0;
    }
    out[n] = desktop[icon];
    out[n++].label = "Open";
    if (icon >= first_file) {
        place = file_path[icon - first_file];
        out[n++] = (struct launch_entry){.icon = ICON_TRACKER, .label = "Copy", .argv = {"/usr/bin/rio-files", "-copy", place, NULL}};
    } else if (strcmp(desktop[icon].argv[0], "/usr/bin/rio-files") == 0) {
        place = desktop[icon].argv[1]; /* a disk or a folder Files opens */
    }
    if (place != NULL) {
        out[n++] = (struct launch_entry){.icon = ICON_PREFERENCES, .label = "Details", .argv = {"/usr/bin/rio-files", "-details", place, NULL}};
    }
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
    if (!same) {
        regrid();
    }
    return !same;
}

const struct launch_entry *launch_menu(uint32_t *count) {
    (void)launch_categories(); /* builds the lists when nothing has yet */
    *count = own.count;
    return own.row;
}

static bool is_category(enum launch_category c) {
    return (int)c >= 0 && (uint32_t)c < launch_categories();
}

const char *launch_category_name(enum launch_category c) {
    return is_category(c) ? submenu[c].name : "";
}

enum icon launch_category_icon(enum launch_category c) {
    return is_category(c) ? submenu[c].icon : ICON_NONE;
}

const struct launch_entry *launch_category(enum launch_category c, uint32_t *count) {
    *count = is_category(c) ? submenu[c].count : 0u;
    return is_category(c) ? submenu[c].row : NULL;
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
    uint32_t lists = launch_categories();
    enum icon found = title != NULL ? icon_among(own.row, own.count, title) : ICON_APP;
    for (uint32_t c = 0; title != NULL && found == ICON_APP && c < lists; c++) {
        found = icon_among(submenu[c].row, submenu[c].count, title);
    }
    return found;
}

struct canvas_rect launch_icon_box(int32_t height, uint32_t i) {
    int32_t step = height * 140 / 1080, size = height * 64 / 1080, col = 0, row = (int32_t)i;
    if (i < ICONS) {
        (void)deskgrid_cell(&grid, icon_key[i], &col, &row); /* not in the grid yet: down the first column, as before */
    }
    return (struct canvas_rect){ICON_X + col * CELL_W - size / 2 - 14, 40 + row * step, size + 28, size + 32};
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
