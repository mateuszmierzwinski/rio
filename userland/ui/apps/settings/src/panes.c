/* The views' rows, read from the running system (minikern's /proc, the
 * mounted volumes, the interfaces) and, where a view sets something, what
 * setting it does. Every read can fail (another kernel, a file gone): a
 * fact that cannot be read says so, and nothing is invented. */
#define _GNU_SOURCE
#include "panes.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "desktop_settings.h"
#include "effects.h"
#include "picture.h"
#include "wallpaper.h"

extern char **environ;

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0 /* not a stamped build */
#endif

#define FILE_ROOM 4096u

/* A whole small file as text ("" when it cannot be read). */
static const char *text_of(const char *path) {
    static char text[FILE_ROOM];
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    return text;
}

/* One row appended to out[*n] (room CONTROLS_MAX): a control of that kind
 * with its label; NULL when the list is full. */
static struct control *row(struct control *out, uint32_t *n, enum control_kind kind, uint32_t id, const char *label) {
    struct control *c = *n < CONTROLS_MAX ? &out[*n] : NULL;
    if (c != NULL) {
        *c = (struct control){.kind = kind, .id = id, .share = FACT_NO_SHARE};
        snprintf(c->label, sizeof c->label, "%s", label);
        (*n)++;
    }
    return c;
}

/* A fact: a label and its printf-made value, with a bar when share is one. */
static void fact_add(struct control *out, uint32_t *n, int32_t share, const char *label, const char *format, ...)
    __attribute__((format(printf, 5, 6)));
static void fact_add(struct control *out, uint32_t *n, int32_t share, const char *label, const char *format, ...) {
    struct control *c = row(out, n, CONTROL_FACT, 0, label);
    va_list args;
    if (c != NULL) {
        va_start(args, format);
        vsnprintf(c->value, sizeof c->value, format, args);
        va_end(args);
        c->share = share;
    }
}

/* One more thing to choose in a select; nothing when it is full. */
static void option_add(struct control *c, const char *text, bool current) {
    if (c != NULL && c->options < OPTIONS_MAX) {
        snprintf(c->option[c->options], sizeof c->option[0], "%s", text);
        c->chosen = current ? c->options : c->chosen;
        c->options++;
    }
}

/* ── Desktop: the clock's form and the windows' frosting ───────────────── */

enum { DESKTOP_CLOCK = 1, DESKTOP_VEIL, DESKTOP_WALLPAPER, DESKTOP_PICK, DESKTOP_PICK_CANCEL };

#define OWN_WALLPAPER "RIO's own"
#define FROM_PICTURE "From picture"
#define SYSTEM_WALLPAPERS "/usr/share/wallpapers"
#define PICK_MAX 256u /* the most lines of a folder the picker shows */

/* The Wallpaper thumbnails as last made: the picture each stands for ("":
 * RIO's own), and its small picture, kept so that a view drawn again every
 * two seconds decodes nothing again. */
static struct {
    char path[OPTIONS_MAX][DESKTOP_WALLPAPER_PATH];
    char made_for[OPTIONS_MAX][DESKTOP_WALLPAPER_PATH];
    struct canvas thumb[OPTIONS_MAX];
    bool made[OPTIONS_MAX];
} wallpapers;

/* The picker "From picture" opens: the folder shown, and its lines. */
static struct {
    bool open;
    char dir[DESKTOP_WALLPAPER_PATH];
    struct list_item item[PICK_MAX];
    uint32_t items;
} picker;

static struct desktop_settings desktop_now(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    FILE *f = fopen(DESKTOP_SETTINGS_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return desktop_settings_parse(text, n);
}

/* Whether a file's name ends as a picture the desktop reads does. */
static bool is_a_picture(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot != NULL && dot != name &&
           (strcasecmp(dot, ".png") == 0 || strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0);
}

/* ── the thumbnails ────────────────────────────────────────────────────── */

/* The small picture of a wallpaper ("": RIO's own, drawn at that size): the
 * picture's middle in a screen's shape. False for a file that cannot be
 * read as a picture, and without memory. */
static bool make_thumb(const char *path, struct canvas *out) {
    struct canvas picture = {0}, blurred = {0};
    bool ok;
    if (path[0] == '\0') {
        ok = wallpaper_own(THUMB_W, THUMB_H, out, &blurred) == 0;
        free(blurred.px);
        return ok;
    }
    out->px = malloc((size_t)THUMB_W * THUMB_H * sizeof *out->px);
    ok = out->px != NULL && picture_load(path, &picture) == 0;
    if (ok) {
        *out = (struct canvas){out->px, THUMB_W, THUMB_H, THUMB_W};
        canvas_scale(out, (struct canvas_rect){0, 0, THUMB_W, THUMB_H}, &picture,
                     wallpaper_cover(picture.width, picture.height, THUMB_W, THUMB_H));
    } else {
        free(out->px);
        *out = (struct canvas){0};
    }
    free(picture.px);
    return ok;
}

/* Option i's thumbnail, made once for the picture it stands for. */
static const struct canvas *thumb_of(uint32_t i) {
    if (!wallpapers.made[i] || strcmp(wallpapers.made_for[i], wallpapers.path[i]) != 0) {
        free(wallpapers.thumb[i].px);
        wallpapers.thumb[i] = (struct canvas){0};
        (void)make_thumb(wallpapers.path[i], &wallpapers.thumb[i]);
        memcpy(wallpapers.made_for[i], wallpapers.path[i], sizeof wallpapers.made_for[0]);
        wallpapers.made[i] = true;
    }
    return wallpapers.thumb[i].px != NULL ? &wallpapers.thumb[i] : NULL;
}

/* One wallpaper offered: its name and the picture it stands for. */
static void offer(struct control *c, const char *name, const char *path, bool current) {
    if (c->options < OPTIONS_MAX - 1u) { /* the last place is "From picture"'s */
        snprintf(wallpapers.path[c->options], sizeof wallpapers.path[0], "%s", path);
        option_add(c, name, current);
    }
}

/* The pictures in a folder offered, in the order of their names, each
 * named without its ending; a folder that is not there offers none. */
static void offer_folder(struct control *c, const char *dir, const char *current) {
    struct dirent **found = NULL;
    int count = scandir(dir, &found, NULL, alphasort);
    for (int i = 0; i < count; i++) {
        char path[DESKTOP_WALLPAPER_PATH], shown[OPTION_TEXT];
        const char *name = found[i]->d_name;
        int len = snprintf(path, sizeof path, "%s/%s", dir, name);
        if (name[0] != '.' && is_a_picture(name) && len > 0 && (size_t)len < sizeof path) {
            snprintf(shown, sizeof shown, "%.*s", (int)(strrchr(name, '.') - name), name);
            offer(c, shown, path, strcmp(path, current) == 0);
        }
        free(found[i]);
    }
    free(found);
}

/* The person's pictures: ~/Pictures. */
static void pictures_folder(char *out, size_t room) {
    const char *home = getenv("HOME");
    snprintf(out, room, "%s/Pictures", home != NULL ? home : "/root");
}

/* The Wallpaper thumbnails: RIO's own, RIO's pictures, the person's, and
 * last "From picture", which opens the picker and, while a picture from
 * elsewhere is the wallpaper, shows that one. */
static void wallpaper_row(struct control *out, uint32_t *n, const struct desktop_settings *d) {
    char pictures[DESKTOP_WALLPAPER_PATH];
    struct control *c = row(out, n, CONTROL_THUMBS, DESKTOP_WALLPAPER, "Wallpaper");
    bool listed = d->wallpaper[0] == '\0';
    offer(c, OWN_WALLPAPER, "", listed);
    offer_folder(c, SYSTEM_WALLPAPERS, d->wallpaper);
    pictures_folder(pictures, sizeof pictures);
    offer_folder(c, pictures, d->wallpaper);
    listed = listed || strcmp(wallpapers.path[c->chosen], d->wallpaper) == 0;
    for (uint32_t i = 0; i < c->options; i++) {
        c->thumb[i] = thumb_of(i);
    }
    snprintf(wallpapers.path[c->options], sizeof wallpapers.path[0], "%s", listed ? "" : d->wallpaper);
    c->thumb[c->options] = listed ? NULL : thumb_of(c->options);
    option_add(c, FROM_PICTURE, !listed);
}

/* ── the picker ────────────────────────────────────────────────────────── */

/* One line of the picker; nothing when it is full, or for a name longer
 * than a line keeps. */
static void pick_line(const char *name, bool folder) {
    if (picker.items < PICK_MAX && strlen(name) < LIST_NAME) { /* a name too long to keep whole is left out: cut, it would name nothing */
        snprintf(picker.item[picker.items].name, sizeof picker.item[0].name, "%.*s", (int)(LIST_NAME - 1u), name);
        picker.item[picker.items].folder = folder;
        picker.items++;
    }
}

/* The folder's lines: the way up (but at the root), its folders, then its
 * pictures, each in the order of their names. Hidden files are left out. */
static void read_the_folder(void) {
    struct dirent **found = NULL;
    int count = scandir(picker.dir, &found, NULL, alphasort);
    picker.items = 0;
    if (strcmp(picker.dir, "/") != 0) {
        pick_line("..", true);
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < count; i++) {
            bool folder = found[i]->d_type == DT_DIR;
            if (found[i]->d_name[0] != '.' && (pass == 0 ? folder : (!folder && is_a_picture(found[i]->d_name)))) {
                pick_line(found[i]->d_name, folder);
            }
        }
    }
    for (int i = 0; i < count; i++) {
        free(found[i]);
    }
    free(found);
}

/* The picker opened on the person's pictures, or on the root without them. */
static void open_the_picker(void) {
    pictures_folder(picker.dir, sizeof picker.dir);
    if (access(picker.dir, R_OK | X_OK) != 0) {
        snprintf(picker.dir, sizeof picker.dir, "/");
    }
    picker.open = true;
    read_the_folder();
}

/* The picker's folder changed to the one above it, or to `name` in it. */
static void go_to(const char *name) {
    char next[DESKTOP_WALLPAPER_PATH];
    char *slash = strrchr(picker.dir, '/');
    if (strcmp(name, "..") == 0) {
        snprintf(next, sizeof next, "%.*s", slash == picker.dir ? 1 : (int)(slash - picker.dir), picker.dir);
    } else if (snprintf(next, sizeof next, "%s%s%s", picker.dir, strcmp(picker.dir, "/") == 0 ? "" : "/", name) >= (int)sizeof next) {
        return; /* a path longer than a wallpaper's may be: nowhere to go */
    }
    snprintf(picker.dir, sizeof picker.dir, "%s", next);
    read_the_folder();
}

/* The picker's rows: where it is, its lines, a way out. */
static uint32_t picker_fill(struct control *out) {
    uint32_t n = 0;
    struct control *c;
    fact_add(out, &n, FACT_NO_SHARE, "Folder", "%s", picker.dir);
    c = row(out, &n, CONTROL_LIST, DESKTOP_PICK, "Choose a picture");
    c->item = picker.item, c->items = picker.items;
    (void)row(out, &n, CONTROL_BUTTON, DESKTOP_PICK_CANCEL, "Cancel");
    return n;
}

static uint32_t desktop_fill(struct control *out) {
    struct desktop_settings d = desktop_now();
    uint32_t n = 0;
    struct control *c;
    if (picker.open) {
        return picker_fill(out);
    }
    c = row(out, &n, CONTROL_SWITCH, DESKTOP_CLOCK, "12-hour clock");
    c->level = d.clock12 ? 1 : 0;
    c = row(out, &n, CONTROL_SLIDER, DESKTOP_VEIL, "Window frosting");
    c->level = (d.veil - DESKTOP_VEIL_MIN) * 100 / (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN);
    wallpaper_row(out, &n, &d);
    return n;
}

/* A line of the picker was pressed: a folder is gone into, a picture
 * becomes the wallpaper and the picker closes. */
static void pick(struct desktop_settings *d, const struct control *c) {
    const struct list_item *item = c->chosen < picker.items ? &picker.item[c->chosen] : NULL;
    char path[DESKTOP_WALLPAPER_PATH];
    if (item == NULL) {
        return;
    }
    if (item->folder) {
        go_to(item->name);
    } else if (snprintf(path, sizeof path, "%s%s%s", picker.dir, strcmp(picker.dir, "/") == 0 ? "" : "/", item->name) < (int)sizeof path) {
        snprintf(d->wallpaper, sizeof d->wallpaper, "%s", path);
        picker.open = false;
    }
}

/* What a set control makes of the settings: the clock, the frosting, the
 * wallpaper pressed among the thumbnails ("From picture" opens the picker
 * and changes nothing yet), or picked in the picker. */
static void desktop_change(struct desktop_settings *d, const struct control *c) {
    if (c->id == DESKTOP_CLOCK) {
        d->clock12 = c->level != 0;
    } else if (c->id == DESKTOP_VEIL) {
        d->veil = DESKTOP_VEIL_MIN + c->level * (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN) / 100;
    } else if (c->id == DESKTOP_WALLPAPER && c->chosen + 1u == c->options) {
        open_the_picker();
    } else if (c->id == DESKTOP_WALLPAPER && c->chosen < c->options) {
        snprintf(d->wallpaper, sizeof d->wallpaper, "%s", wallpapers.path[c->chosen]);
    } else if (c->id == DESKTOP_PICK) {
        pick(d, c);
    } else if (c->id == DESKTOP_PICK_CANCEL) {
        picker.open = false;
    }
}

/* The setting changed, the file written beside itself and renamed over:
 * displayd, which watches it, never reads half. */
static void desktop_act(const struct control *c) {
    struct desktop_settings d = desktop_now();
    char text[DESKTOP_SETTINGS_BYTES];
    FILE *f = fopen(DESKTOP_SETTINGS_PATH ".new", "w");
    size_t n;
    desktop_change(&d, c);
    n = desktop_settings_format(&d, text);
    if (f != NULL && fwrite(text, 1, n, f) == n && fclose(f) == 0) {
        (void)rename(DESKTOP_SETTINGS_PATH ".new", DESKTOP_SETTINGS_PATH);
    } else if (f != NULL) {
        fclose(f);
    }
}

/* ── Display: the mode, chosen from what the board has ─────────────────── */

enum { DISPLAY_MODE = 1, DISPLAY_RATE };
#define MODE_TOOL "/usr/bin/rio-display-mode" /* stops the desktop, changes the mode, starts it again */

static uint32_t display_fill(struct control *out) {
    const char *display = text_of("/proc/display");
    char mode[OPTION_TEXT] = "", modes[96] = "", mhz[24] = "", rate[OPTION_TEXT];
    uint32_t n = 0;
    struct control *c = row(out, &n, CONTROL_SELECT, DISPLAY_MODE, "Resolution");
    (void)facts_value(display, "mode", mode, sizeof mode);
    (void)facts_value(display, "modes", modes, sizeof modes);
    for (char *save = NULL, *m = strtok_r(modes, " ", &save); m != NULL; m = strtok_r(NULL, " ", &save)) {
        option_add(c, m, strcmp(m, mode) == 0);
    }
    if (c->options == 0) {
        option_add(c, mode[0] != '\0' ? mode : "unknown", true); /* a kernel that lists no modes: the one it runs */
    }
    c = row(out, &n, CONTROL_SELECT, DISPLAY_RATE, "Refresh rate");
    (void)facts_value(display, "refresh_mhz", mhz, sizeof mhz);
    facts_refresh(mhz, rate, sizeof rate);
    option_add(c, rate, true); /* the transmitter has one rate for each mode */
    return n;
}

/* Another resolution chosen: the tool is started on its own, since the
 * desktop, and this program with it, is stopped while the mode changes. */
static void display_act(const struct control *c) {
    posix_spawnattr_t attr;
    pid_t pid;
    char *const argv[] = {(char *)MODE_TOOL, (char *)c->option[c->chosen], NULL};
    if (c->id != DISPLAY_MODE || c->chosen >= c->options || posix_spawnattr_init(&attr) != 0) {
        return;
    }
    (void)posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    (void)posix_spawn(&pid, MODE_TOOL, NULL, &attr, argv, environ);
    (void)posix_spawnattr_destroy(&attr);
}

/* The first interface that is up, not the loopback, with an IPv4 address. */
static const struct ifaddrs *wired(const struct ifaddrs *all) {
    for (const struct ifaddrs *a = all; a != NULL; a = a->ifa_next) {
        if (a->ifa_addr != NULL && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP) != 0 &&
            (a->ifa_flags & IFF_LOOPBACK) == 0) {
            return a;
        }
    }
    return NULL;
}

static uint32_t network_fill(struct control *out) {
    struct ifaddrs *all = NULL;
    char ip[INET_ADDRSTRLEN] = "", mask[INET_ADDRSTRLEN] = "";
    uint32_t n = 0;
    const struct ifaddrs *a = getifaddrs(&all) == 0 ? wired(all) : NULL;
    if (a == NULL) {
        fact_add(out, &n, FACT_NO_SHARE, "Connection", "none: no interface is up with an address");
    } else {
        (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, ip, sizeof ip);
        if (a->ifa_netmask != NULL) {
            (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_netmask)->sin_addr, mask, sizeof mask);
        }
        fact_add(out, &n, FACT_NO_SHARE, "Connection", "wired, up");
        fact_add(out, &n, FACT_NO_SHARE, "Interface", "%.15s", a->ifa_name);
        fact_add(out, &n, FACT_NO_SHARE, "Address", "%s", ip);
        fact_add(out, &n, FACT_NO_SHARE, "Netmask", "%s", mask[0] != '\0' ? mask : "unknown");
        fact_add(out, &n, FACT_NO_SHARE, "Configured", "by DHCP, at start");
    }
    if (all != NULL) {
        freeifaddrs(all);
    }
    return n;
}

/* One mounted volume: how full it is. */
static void volume_fact(struct control *out, uint32_t *n, const char *label, const char *mount) {
    struct statvfs v;
    char used[24], total[24];
    uint64_t all, taken;
    if (statvfs(mount, &v) != 0 || v.f_blocks == 0) {
        return;
    }
    all = (uint64_t)v.f_blocks * v.f_frsize, taken = all - (uint64_t)v.f_bfree * v.f_frsize;
    facts_size(taken, used, sizeof used);
    facts_size(all, total, sizeof total);
    fact_add(out, n, facts_share(taken, all), label, "%s of %s used", used, total);
}

/* minikern's /proc/volumes: "device type label uuid bytes mount options",
 * a mounted one's mount a path. */
static uint32_t storage_fill(struct control *out) {
    const char *volumes = text_of("/proc/volumes");
    uint32_t n = 0;
    for (const char *line = volumes; line != NULL && *line != '\0'; line = strchr(line, '\n'), line += line != NULL) {
        char device[32], type[16], label[32], uuid[48], mount[64], name[FACT_LABEL];
        unsigned long long bytes = 0;
        if (sscanf(line, "%31s %15s %31s %47s %llu %63s", device, type, label, uuid, &bytes, mount) == 6 && mount[0] == '/') {
            snprintf(name, sizeof name, "%.12s (%.20s)", label, mount);
            volume_fact(out, &n, name, mount);
        }
    }
    if (n == 0) {
        volume_fact(out, &n, "This disk (/)", "/"); /* another kernel: at least the root */
    }
    return n;
}

static uint32_t sound_fill(struct control *out) {
    const char *areas = text_of("/proc/areas");
    const char *line = strstr(areas, "core.servers.audio.playback ");
    bool serving = line != NULL && strstr(line, " 0 mapped") == NULL && strstr(line, " mapped") != NULL;
    uint32_t n = 0;
    fact_add(out, &n, FACT_NO_SHARE, "Sound server", "%s", serving ? "running" : "not running");
    fact_add(out, &n, FACT_NO_SHARE, "Output", "%s", access("/dev/pcm0", F_OK) == 0 ? "HDMI (/dev/pcm0)" : "no device");
    fact_add(out, &n, FACT_NO_SHARE, "Format", "48 kHz, mixed in 32-bit float");
    return n;
}

#define RELEASE_CHANNEL "Alpha"

static uint32_t about_fill(struct control *out) {
    struct utsname u = {0};
    struct sysinfo si = {0};
    char built[32], memory[24], host[64] = "unknown";
    uint32_t n = 0, cpus = facts_processors(text_of("/proc/cpuinfo"));
    (void)uname(&u);
    (void)sysinfo(&si);
    (void)gethostname(host, sizeof host - 1u);
    facts_build_time(RIO_BUILD, built, sizeof built);
    facts_size((uint64_t)si.totalram * (si.mem_unit != 0 ? si.mem_unit : 1u), memory, sizeof memory);
    fact_add(out, &n, FACT_NO_SHARE, "System", "RIO OS %s.%llu", RIO_VERSION, (unsigned long long)RIO_BUILD);
    fact_add(out, &n, FACT_NO_SHARE, "Release channel", RELEASE_CHANNEL);
    fact_add(out, &n, FACT_NO_SHARE, "Built", "%s", built);
    fact_add(out, &n, FACT_NO_SHARE, "Kernel", "%.24s %.24s", u.sysname, u.release);
    fact_add(out, &n, FACT_NO_SHARE, "Computer name", "%.60s", host);
    fact_add(out, &n, FACT_NO_SHARE, "Processor", "%u x RISC-V 64-bit (%.16s)", cpus, u.machine);
    fact_add(out, &n, FACT_NO_SHARE, "Memory", "%s", memory);
    fact_add(out, &n, FACT_NO_SHARE, "Uptime", "%ld h %ld min", si.uptime / 3600, si.uptime / 60 % 60);
    return n;
}

/* ── Software Update: a button that has nothing to ask yet ─────────────── */

enum { UPDATE_CHECK = 1 };
static bool update_checked; /* the button was pressed since this program started */

static uint32_t update_fill(struct control *out) {
    uint32_t n = 0;
    struct control *c;
    fact_add(out, &n, FACT_NO_SHARE, "Installed", "RIO OS %s.%llu", RIO_VERSION, (unsigned long long)RIO_BUILD);
    fact_add(out, &n, FACT_NO_SHARE, "Update source", "none configured");
    fact_add(out, &n, FACT_NO_SHARE, "Status", "%s",
             update_checked ? "Checked: there is no update source to ask yet" : "Not checked");
    c = row(out, &n, CONTROL_BUTTON, UPDATE_CHECK, "Check for updates");
    (void)c;
    return n;
}

/* A dummy for now (Matt, 2026-12-24): it says that it looked and that there
 * is nowhere to look, which is the truth. */
static void update_act(const struct control *c) {
    update_checked = update_checked || c->id == UPDATE_CHECK;
}

static const struct pane all_panes[] = {
    {.name = "Desktop", .icon = ICON_PREFERENCES, .about = "How the desktop looks and tells the time.", .fill = desktop_fill, .act = desktop_act},
    {.name = "Display", .icon = ICON_MONITOR, .about = "The screen this computer shows on.", .fill = display_fill, .act = display_act},
    {.name = "Network", .icon = ICON_BROWSER, .about = "How this computer is connected.", .fill = network_fill},
    {.name = "Storage", .icon = ICON_DRIVE, .about = "The disks in use and how full they are.", .fill = storage_fill},
    {.name = "Sound", .icon = ICON_MEDIA, .about = "Where sound goes.", .fill = sound_fill},
    {.name = "This RIO OS", .icon = ICON_HOME, .about = "What this system is.", .fill = about_fill},
    {.name = "Software Update", .icon = ICON_CALENDAR, .about = "The installed version and where new ones come from.", .fill = update_fill, .act = update_act},
};

const struct pane *panes(uint32_t *count) {
    *count = sizeof all_panes / sizeof all_panes[0];
    return all_panes;
}
