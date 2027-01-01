/* The views' rows, read from the running system (minikern's /proc, the
 * mounted volumes, the interfaces) and, where a view sets something, what
 * setting it does. Every read can fail (another kernel, a file gone): a
 * fact that cannot be read says so, and nothing is invented. */
#define _GNU_SOURCE
#include "panes.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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

#include <sys/wait.h>
#include "desktop_settings.h"
#include "effects.h"
#include "mixer.h"
#include "soundapply.h"
#include "soundeffect.h"
#include "soundout.h"
#include "usbin.h"
#include "btstatus.h"
#include "netconf.h"
#include "picture.h"
#include "wallpaper.h"
#include "theme.h"
#include "tzfile.h"
#include "hardware.h"
#include "policyconf.h"
#include "png.h"
#include "printersconf.h"
#include "riogpio.h"
#include "wifistat.h"
#include <time.h>

extern char **environ;

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0 /* not a stamped build */
#endif

#define FILE_ROOM 4096u
#define PATH_ROOM 256u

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

/* A file's new text written beside it and renamed over it, so that nobody
 * reads half of it and a failure leaves the old one. False when it failed. */
static bool write_whole(const char *path, const char *text, size_t n) {
    char beside[PATH_ROOM];
    FILE *f;
    if (snprintf(beside, sizeof beside, "%s.new", path) >= (int)sizeof beside) {
        return false;
    }
    f = fopen(beside, "w");
    if (f == NULL) {
        return false;
    }
    if (fwrite(text, 1, n, f) != n) {
        fclose(f);
        return false;
    }
    return fclose(f) == 0 && rename(beside, path) == 0;
}

/* One of RIO's tools started in a session of its own (it may stop the
 * desktop, and this program with it). Waited for when asked: true when it
 * then ended well; not waited for, true when it started. */
static bool run_tool(char *const argv[], bool wait) {
    posix_spawnattr_t attr;
    pid_t pid = 0;
    int status = 0;
    bool started;
    if (posix_spawnattr_init(&attr) != 0) {
        return false;
    }
    (void)posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    started = posix_spawn(&pid, argv[0], NULL, &attr, argv, environ) == 0;
    (void)posix_spawnattr_destroy(&attr);
    if (!started || !wait) {
        return started;
    }
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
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

#define LIVE_MARK '\x01' /* before a live theme's word, where a wallpaper has its path (no path begins so) */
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

/* A live theme's small picture: how it looks at this time of day. */
static int live_thumb(const char *word, struct canvas *out, struct canvas *blurred) {
    time_t t = time(NULL);
    struct tm tm;
    struct theme_look look;
    localtime_r(&t, &tm);
    look = theme_look_at(theme_named(word), (uint32_t)(tm.tm_hour * 60 + tm.tm_min));
    return wallpaper_live(&look, THUMB_W, THUMB_H, out, blurred);
}

/* The small picture of a wallpaper ("": RIO's own, drawn at that size; a
 * live theme's word after LIVE_MARK: that theme now): otherwise the
 * picture's middle in a screen's shape. False for a file that cannot be
 * read as a picture, and without memory. */
static bool make_thumb(const char *path, struct canvas *out) {
    struct canvas picture = {0}, blurred = {0};
    bool ok;
    if (path[0] == '\0' || path[0] == LIVE_MARK) {
        ok = (path[0] == '\0' ? wallpaper_own(THUMB_W, THUMB_H, out, &blurred) : live_thumb(path + 1, out, &blurred)) == 0;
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

/* The live themes offered, each as LIVE_MARK and its word where a picture
 * has its path. */
static void offer_themes(struct control *c, enum theme current) {
    for (int t = THEME_SPRING; t < THEME_COUNT; t++) {
        char marked[DESKTOP_THEME_WORD + 1u];
        snprintf(marked, sizeof marked, "%c%s", LIVE_MARK, theme_word((enum theme)t));
        offer(c, theme_title((enum theme)t), marked, (enum theme)t == current);
    }
}

/* The thumbnails: the live themes, RIO's own, RIO's pictures, the person's, and
 * last "From picture", which opens the picker and, while a picture from
 * elsewhere is the wallpaper, shows that one. */
static void wallpaper_row(struct control *out, uint32_t *n, const struct desktop_settings *d) {
    char pictures[DESKTOP_WALLPAPER_PATH];
    struct control *c = row(out, n, CONTROL_THUMBS, DESKTOP_WALLPAPER, "Live themes and wallpapers");
    bool live = theme_named(d->theme) != THEME_NONE, listed = live || d->wallpaper[0] == '\0';
    offer_themes(c, theme_named(d->theme));
    offer(c, OWN_WALLPAPER, "", !live && d->wallpaper[0] == '\0');
    offer_folder(c, SYSTEM_WALLPAPERS, live ? "" : d->wallpaper);
    pictures_folder(pictures, sizeof pictures);
    offer_folder(c, pictures, live ? "" : d->wallpaper);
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
        d->theme[0] = '\0';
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
    } else if (c->id == DESKTOP_WALLPAPER && c->chosen < c->options && wallpapers.path[c->chosen][0] == LIVE_MARK) {
        snprintf(d->theme, sizeof d->theme, "%s", wallpapers.path[c->chosen] + 1);
    } else if (c->id == DESKTOP_WALLPAPER && c->chosen < c->options) {
        snprintf(d->wallpaper, sizeof d->wallpaper, "%s", wallpapers.path[c->chosen]);
        d->theme[0] = '\0'; /* a picture chosen: no live theme */
    } else if (c->id == DESKTOP_PICK) {
        pick(d, c);
    } else if (c->id == DESKTOP_PICK_CANCEL) {
        picker.open = false;
    }
}

/* The setting changed and its file written whole: displayd, which watches
 * it, never reads half. */
static void desktop_act(const struct control *c) {
    struct desktop_settings d = desktop_now();
    char text[DESKTOP_SETTINGS_BYTES];
    desktop_change(&d, c);
    (void)write_whole(DESKTOP_SETTINGS_PATH, text, desktop_settings_format(&d, text));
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
    char *const argv[] = {(char *)MODE_TOOL, (char *)c->option[c->chosen], NULL};
    if (c->id == DISPLAY_MODE && c->chosen < c->options) {
        (void)run_tool(argv, false);
    }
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

/* ── Network: the computer's name, and its address by DHCP or by hand ──── */

enum { NET_NAME = 1, NET_MODE, NET_ADDRESS, NET_NETMASK, NET_GATEWAY, NET_DNS, NET_APPLY };
enum { TYPED_ADDRESS, TYPED_NETMASK, TYPED_GATEWAY, TYPED_DNS, TYPED_FIELDS };

#define NETWORK_TOOL "/sbin/rio-network" /* puts /etc/rio/network.conf in force */
#define HOSTNAME_PATH "/etc/hostname"
#define ROUTE_TOOL "/sbin/route"

/* What the person has set in the view and not applied yet: kept here, since
 * the rows are made anew every two seconds and after every key. */
static struct {
    bool loaded;
    bool manual;
    char name[FACT_VALUE];
    char typed[TYPED_FIELDS][FACT_VALUE];
    char status[FACT_VALUE]; /* what the last Apply came to; "" before one, and after a change */
} net;

/* A program started with what it prints going into a pipe: its pid and the
 * pipe's reading end, or 0. The program is started itself, with its
 * arguments as they are: no shell reads them. */
static pid_t started_into_a_pipe(char *const argv[], int *reading) {
    posix_spawn_file_actions_t to_the_pipe;
    int ends[2];
    pid_t pid = 0;
    if (pipe(ends) != 0) {
        return 0;
    }
    if (posix_spawn_file_actions_init(&to_the_pipe) == 0) {
        (void)posix_spawn_file_actions_adddup2(&to_the_pipe, ends[1], STDOUT_FILENO);
        (void)posix_spawn_file_actions_addclose(&to_the_pipe, ends[0]);
        if (posix_spawn(&pid, argv[0], &to_the_pipe, NULL, argv, environ) != 0) {
            pid = 0;
        }
        (void)posix_spawn_file_actions_destroy(&to_the_pipe);
    }
    close(ends[1]);
    if (pid == 0) {
        close(ends[0]);
    }
    *reading = ends[0];
    return pid;
}

/* What a program printed, as text ("" when it could not be run). */
static const char *printed_by(char *const argv[]) {
    static char text[FILE_ROOM];
    int reading = -1;
    pid_t pid = started_into_a_pipe(argv, &reading);
    size_t n = 0;
    ssize_t got = 0;
    while (pid != 0 && n < sizeof text - 1u && (got = read(reading, text + n, sizeof text - 1u - n)) > 0) {
        n += (size_t)got;
    }
    if (pid != 0) {
        close(reading);
        (void)waitpid(pid, NULL, 0);
    }
    text[n] = '\0';
    return text;
}

/* The address in force now: the wired interface's, the default route's
 * gateway, the first name server. False when no interface is up with one;
 * its name into ifname (room IF_NAMESIZE). */
static bool network_now(struct netconf *now, char *ifname) {
    struct ifaddrs *all = NULL;
    const struct ifaddrs *a = getifaddrs(&all) == 0 ? wired(all) : NULL;
    *now = (struct netconf){0};
    if (a != NULL) {
        (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, now->address, sizeof now->address);
        snprintf(ifname, IF_NAMESIZE, "%s", a->ifa_name);
    }
    if (a != NULL && a->ifa_netmask != NULL) {
        (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_netmask)->sin_addr, now->netmask, sizeof now->netmask);
    }
    if (all != NULL) {
        freeifaddrs(all);
    }
    (void)netconf_gateway(printed_by((char *const[]){(char *)ROUTE_TOOL, (char *)"-n", NULL}), now->gateway);
    (void)netconf_nameserver(text_of("/etc/resolv.conf"), now->dns);
    return a != NULL;
}

/* The view's fields as the system is: the name, the way saved, and in the
 * fields the saved manual address, or, without one, the one in force (what
 * somebody going over to Manual most likely wants to keep). */
static void net_load(void) {
    const char *saved_text = text_of(NETCONF_PATH);
    struct netconf saved = netconf_parse(saved_text, strlen(saved_text)), now;
    char ifname[IF_NAMESIZE] = "";
    const struct netconf *from = saved.manual ? &saved : &now;
    (void)network_now(&now, ifname);
    net.manual = saved.manual;
    if (gethostname(net.name, sizeof net.name) != 0) {
        net.name[0] = '\0';
    }
    net.name[sizeof net.name - 1u] = '\0';
    snprintf(net.typed[TYPED_ADDRESS], FACT_VALUE, "%s", from->address);
    snprintf(net.typed[TYPED_NETMASK], FACT_VALUE, "%s", from->netmask);
    snprintf(net.typed[TYPED_GATEWAY], FACT_VALUE, "%s", from->gateway);
    snprintf(net.typed[TYPED_DNS], FACT_VALUE, "%s", from->dns);
    net.loaded = true;
}

/* A text field with what is typed in it so far. */
static void field_add(struct control *out, uint32_t *n, uint32_t id, const char *label, const char *typed) {
    struct control *c = row(out, n, CONTROL_FIELD, id, label);
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%s", typed);
    }
}

/* Manual: the four fields to type the address in. */
static void manual_rows(struct control *out, uint32_t *n) {
    field_add(out, n, NET_ADDRESS, "IP address", net.typed[TYPED_ADDRESS]);
    field_add(out, n, NET_NETMASK, "Netmask", net.typed[TYPED_NETMASK]);
    field_add(out, n, NET_GATEWAY, "Gateway", net.typed[TYPED_GATEWAY]);
    field_add(out, n, NET_DNS, "DNS server", net.typed[TYPED_DNS]);
}

/* DHCP: the address as it was given, to read. */
static void dhcp_rows(struct control *out, uint32_t *n) {
    struct netconf now;
    char ifname[IF_NAMESIZE] = "";
    if (!network_now(&now, ifname)) {
        fact_add(out, n, FACT_NO_SHARE, "Connection", "none: no interface is up with an address");
        return;
    }
    fact_add(out, n, FACT_NO_SHARE, "IP address", "%s", now.address);
    fact_add(out, n, FACT_NO_SHARE, "Netmask", "%s", now.netmask[0] != '\0' ? now.netmask : "unknown");
    fact_add(out, n, FACT_NO_SHARE, "Gateway", "%s", now.gateway[0] != '\0' ? now.gateway : "none");
    fact_add(out, n, FACT_NO_SHARE, "DNS server", "%s", now.dns[0] != '\0' ? now.dns : "none");
}

static uint32_t network_fill(struct control *out) {
    uint32_t n = 0;
    struct control *c;
    if (!net.loaded) {
        net_load();
    }
    field_add(out, &n, NET_NAME, "Computer name", net.name);
    c = row(out, &n, CONTROL_SELECT, NET_MODE, "Configure");
    option_add(c, "DHCP", !net.manual);
    option_add(c, "Manual", net.manual);
    if (net.manual) {
        manual_rows(out, &n);
    } else {
        dhcp_rows(out, &n);
    }
    (void)row(out, &n, CONTROL_BUTTON, NET_APPLY, "Apply");
    if (net.status[0] != '\0') {
        fact_add(out, &n, FACT_NO_SHARE, "", "%s", net.status);
    }
    return n;
}

/* The computer's name set now and for the next start. */
static bool name_the_computer(const char *name) {
    char line[FACT_VALUE + 1u];
    int n = snprintf(line, sizeof line, "%s\n", name);
    return sethostname(name, strlen(name)) == 0 && write_whole(HOSTNAME_PATH, line, (size_t)n);
}

/* The setting saved and put in force (rio-network), then the computer
 * named: NULL, or what failed. A setting the network would not take is not
 * left saved for the next start to trip over: the one before is written
 * back and put in force again. */
static const char *put_in_force(const struct netconf *c) {
    char text[NETCONF_BYTES], before[NETCONF_BYTES];
    char *const argv[] = {(char *)NETWORK_TOOL, (char *)"apply", NULL};
    size_t n = netconf_format(c, text);
    snprintf(before, sizeof before, "%.*s", (int)(sizeof before - 1u), text_of(NETCONF_PATH));
    if (n == 0 || !write_whole(NETCONF_PATH, text, n)) {
        return "The setting could not be saved. Nothing was changed.";
    }
    if (!run_tool(argv, true)) {
        (void)write_whole(NETCONF_PATH, before, strlen(before));
        (void)run_tool(argv, true);
        return "The network would not take this setting. Nothing was changed.";
    }
    return name_the_computer(net.name) ? NULL : "The network is set, but the computer's name could not be.";
}

/* Apply: what is typed is checked, and only when all of it is right saved
 * and put in force. With DHCP chosen the typed address is kept beside it
 * when it is a whole one, for the day Manual is chosen again. */
static void net_apply(void) {
    struct netconf c;
    const char *fault = netconf_typed(net.typed[TYPED_ADDRESS], net.typed[TYPED_NETMASK], net.typed[TYPED_GATEWAY],
                                      net.typed[TYPED_DNS], &c);
    if (!net.manual) {
        fault = NULL;
    }
    c.manual = net.manual;
    if (!netconf_name_ok(net.name)) {
        fault = "A computer's name is letters, digits and hyphens, 63 at most.";
    }
    fault = fault != NULL ? fault : put_in_force(&c);
    snprintf(net.status, sizeof net.status, "%s", fault != NULL ? fault : "Applied.");
    net.loaded = fault != NULL; /* applied: the view shows the system again */
}

/* A control of the view set: what is typed or chosen is kept until Apply. */
static void network_act(const struct control *c) {
    switch (c->id) {
    case NET_APPLY:
        net_apply();
        return;
    case NET_MODE:
        net.manual = c->chosen == 1u;
        break;
    case NET_NAME:
        snprintf(net.name, sizeof net.name, "%s", c->value);
        break;
    case NET_ADDRESS:
    case NET_NETMASK:
    case NET_GATEWAY:
    case NET_DNS:
        snprintf(net.typed[c->id - NET_ADDRESS], FACT_VALUE, "%s", c->value);
        break;
    default:
        return;
    }
    net.status[0] = '\0';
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

/* ── Memory: where it is ────────────────────────────────────────────────── */

static void part_add(struct control *c, enum chart_tone tone, const char *name, const char *note, uint64_t amount) {
    struct chart_part *p = c->parts < CHART_PARTS ? &c->part[c->parts++] : NULL;
    if (p != NULL) {
        *p = (struct chart_part){.amount = amount, .tone = tone};
        snprintf(p->name, sizeof p->name, "%s", name);
        snprintf(p->note, sizeof p->note, "%s", note);
    }
}

/* minikern's /proc/meminfo, as one bar and its parts, then the sums a
 * person asks for: what a program could still get, and the swap. */
static uint32_t memory_fill(struct control *out) {
    struct memory_facts m;
    char a[24], b[24];
    uint32_t n = 0;
    struct control *c = row(out, &n, CONTROL_CHART, 0, "Memory");
    facts_memory(text_of("/proc/meminfo"), &m);
    part_add(c, TONE_USED, "In use", "programs and the system", m.used);
    part_add(c, TONE_CACHE, "File cache", "files kept in memory; freed when needed", m.cached);
    part_add(c, TONE_DIRTY, "Waiting to be written", "changes not yet on a disk", m.dirty);
    part_add(c, TONE_DEVICES, "Devices", "shared with the display, sound and GPU", m.devices);
    part_add(c, TONE_FREE, "Free", "", m.free);
    facts_size(m.total, a, sizeof a);
    fact_add(out, &n, FACT_NO_SHARE, "Installed", "%s", a);
    facts_size(m.available, a, sizeof a);
    fact_add(out, &n, facts_share(m.available, m.total), "Available to programs", "%s (free and unused cache)", a);
    facts_size(m.swap_total - (m.swap_free < m.swap_total ? m.swap_free : m.swap_total), a, sizeof a);
    facts_size(m.swap_total, b, sizeof b);
    fact_add(out, &n, FACT_NO_SHARE, "Swap", m.swap_total != 0 ? "%s of %s used" : "none", a, b);
    return n;
}

/* ── Sound: the output, the 3D effect, the volumes ─────────────────────── */

enum {
    SOUND_OUTPUT = 1,
    SOUND_INPUT,
    SOUND_FORMAT,
    SOUND_EFFECT,
    SOUND_MASTER,
    SOUND_EFFECT_RESET,
    SOUND_EFFECT_PARAM,                                      /* + the parameter's place in the effect */
    SOUND_PROGRAM = SOUND_EFFECT_PARAM + EFFECT_PARAMS_MAX, /* + the program's slot */
};

/* The streams area, mapped the first time it can be (the sound server may
 * start after this program). */
static struct streams_area *sound_area(void) {
    static struct streams_area *area;
    if (area == NULL) {
        area = mixer_attach();
    }
    return area;
}

/* A slider that acts while it is dragged: a volume is heard as it moves. */
static void volume_add(struct control *out, uint32_t *n, uint32_t id, const char *label, uint32_t percent) {
    struct control *c = row(out, n, CONTROL_SLIDER, id, label);
    if (c != NULL) {
        c->level = (int32_t)percent, c->live = true;
    }
}

/* One parameter of the effect as a short slider that is heard while it is
 * dragged, its value and unit said after it. */
static void effect_param_row(struct control *out, uint32_t *n, const struct effect_choice *now, uint32_t place) {
    const struct effect_param *p = &now->effect->param[place];
    struct control *c = row(out, n, CONTROL_SLIDER, SOUND_EFFECT_PARAM + place, p->label);
    if (c != NULL) {
        c->level = effect_param_level(p, now->value[place]);
        c->live = c->beside = true;
        effect_param_shown_text(p, now->value[place], c->value);
    }
}

/* The 3D effect: none, or one of the effects offered (soundd's
 * effect_params.h), and under it what can be set on the one that plays:
 * a slider for each of its parameters, and the way back to its defaults. */
static void effect_rows(struct control *out, uint32_t *n, const struct streams_area *a) {
    struct effect_choice now;
    struct control *c = row(out, n, CONTROL_SELECT, SOUND_EFFECT, "3D effect");
    soundeffect_now(a, &now);
    for (uint32_t i = 0; i < effects_offered(); i++) {
        option_add(c, effect_at(i)->name, effect_at(i) == now.effect);
    }
    for (uint32_t place = 0; place < now.effect->params; place++) {
        effect_param_row(out, n, &now, place);
    }
    if (now.effect->params != 0) {
        (void)row(out, n, CONTROL_BUTTON, SOUND_EFFECT_RESET, "Reset to defaults");
    }
}

/* The choice asked of the sound server and, when `kept`, written where the
 * server reads it when it starts (EFFECT_CONF): heard at once, and there
 * again after a restart. */
static void take_up_the_effect(struct streams_area *a, const struct effect_choice *c, bool kept) {
    char text[EFFECT_CONF_ROOM];
    size_t n = kept ? effect_choice_format(c, text, sizeof text) : 0;
    soundeffect_ask(a, c);
    if (n != 0) {
        (void)write_whole(EFFECT_CONF, text, n);
    }
}

/* Another effect chosen: it starts at its defaults. */
static void choose_the_effect(struct streams_area *a, const struct control *c) {
    struct effect_choice wanted;
    if (effect_at(c->chosen) != NULL) {
        effect_choice_defaults(&wanted, effect_at(c->chosen));
        take_up_the_effect(a, &wanted, true);
    }
}

/* The effect that plays put back to its defaults. */
static void reset_the_effect(struct streams_area *a, const struct control *c) {
    struct effect_choice now;
    (void)c;
    soundeffect_now(a, &now);
    effect_choice_defaults(&now, now.effect);
    take_up_the_effect(a, &now, true);
}

/* A parameter's slider moved: heard at every step of the drag, written to
 * the file once, when the slider is let go. */
static void set_the_effect_param(struct streams_area *a, const struct control *c) {
    struct effect_choice now;
    uint32_t place = c->id - SOUND_EFFECT_PARAM;
    soundeffect_now(a, &now);
    if (place < now.effect->params) {
        now.value[place] = effect_param_at_level(&now.effect->param[place], c->level);
        take_up_the_effect(a, &now, !c->dragging);
    }
}

/* A parameter's slider under the pointer: its value said for its level. */
static void sound_say(struct control *c) {
    const struct streams_area *a = sound_area();
    struct effect_choice now;
    uint32_t place = c->id - SOUND_EFFECT_PARAM;
    if (a == NULL || c->id < SOUND_EFFECT_PARAM) {
        return;
    }
    soundeffect_now(a, &now);
    if (place < now.effect->params) {
        effect_param_shown_text(&now.effect->param[place], effect_param_at_level(&now.effect->param[place], c->level), c->value);
    }
}

/* The programs playing now, each with its own volume. */
static void program_rows(struct control *out, uint32_t *n, const struct streams_area *a) {
    struct mixer_stream playing[STREAMS_SLOTS];
    uint32_t count = mixer_streams(a, playing, STREAMS_SLOTS);
    for (uint32_t i = 0; i < count; i++) {
        volume_add(out, n, SOUND_PROGRAM + playing[i].slot, playing[i].name, playing[i].percent);
    }
    if (count == 0) {
        fact_add(out, n, FACT_NO_SHARE, "Now playing", "no app is playing right now");
    }
}

/* A small text file read whole into `text`; false when it is not there or too long. */
static bool read_small_file(const char *path, char *text, size_t room) {
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, room - 1u, f) : 0;
    bool whole = f != NULL && feof(f);
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    return whole;
}

/* The outputs there are now, kept for the row's choice to name one. */
static struct soundout outputs[SOUNDOUT_MAX];
static uint32_t output_count;

/* Where sound goes: the jack, or a USB sound device that is plugged in. */
static void output_row(struct control *out, uint32_t *n) {
    uint32_t chosen = 0;
    struct control *c = row(out, n, CONTROL_SELECT, SOUND_OUTPUT, "Output");
    output_count = soundapply_list(outputs, SOUNDOUT_MAX, &chosen);
    for (uint32_t i = 0; i < output_count; i++) {
        option_add(c, outputs[i].name, i == chosen);
    }
}

/* The output chosen: written into soundd's options, and the server restarted. */
static void choose_the_output(uint32_t which) {
    if (which < output_count) {
        (void)soundapply_choose(&outputs[which]);
    }
}

/* The microphones there are now, kept for the row's choice to name one. */
static struct usbin inputs[USBIN_MAX];
static uint32_t input_count;

/* Where sound is recorded from: a USB microphone that is plugged in. */
static void input_row(struct control *out, uint32_t *n) {
    char kernel[2048], choice[32];
    uint32_t chosen;
    struct control *c;
    input_count = usbin_list(read_small_file(USBIN_LIST, kernel, sizeof kernel) ? kernel : NULL, inputs, USBIN_MAX);
    if (input_count == 0) {
        fact_add(out, n, FACT_NO_SHARE, "Input", "no microphone is plugged in");
        return;
    }
    c = row(out, n, CONTROL_SELECT, SOUND_INPUT, "Input");
    chosen = usbin_chosen(inputs, input_count, read_small_file(USBIN_CHOICE, choice, sizeof choice) ? choice : NULL);
    for (uint32_t i = 0; i < input_count; i++) {
        option_add(c, inputs[i].name, i == chosen);
    }
}

/* The input chosen: its ids kept in a file the programs that record read. */
static void choose_the_input(uint32_t which) {
    char choice[32];
    FILE *f = which < input_count && usbin_choice(&inputs[which], choice, sizeof choice) ? fopen(USBIN_CHOICE, "w") : NULL;
    if (f != NULL) {
        fputs(choice, f);
        fclose(f);
    }
}

static uint32_t sound_fill(struct control *out) {
    const struct streams_area *a = sound_area();
    uint32_t n = 0;
    if (a == NULL || !mixer_serving(a)) {
        fact_add(out, &n, FACT_NO_SHARE, "Sound server", "not running");
        return n;
    }
    output_row(out, &n);
    input_row(out, &n);
    option_add(row(out, &n, CONTROL_SELECT, SOUND_FORMAT, "Format"), "48 kHz, stereo", true);
    effect_rows(out, &n, a);
    volume_add(out, &n, SOUND_MASTER, "Global audio volume", mixer_master(a));
    program_rows(out, &n, a);
    return n;
}

/* The mixer's rows: the master, and each program playing. */
static uint32_t mixer_fill(struct control *out) {
    const struct streams_area *a = sound_area();
    uint32_t n = 0;
    if (a == NULL || !mixer_serving(a)) {
        fact_add(out, &n, FACT_NO_SHARE, "", "No sound server is running.");
        return n;
    }
    volume_add(out, &n, SOUND_MASTER, "Global audio volume", mixer_master(a));
    program_rows(out, &n, a);
    return n;
}

static void set_the_master(struct streams_area *a, const struct control *c) {
    mixer_set_master(a, (uint32_t)c->level);
}

static void set_a_program(struct streams_area *a, const struct control *c) {
    mixer_set_stream(a, c->id - SOUND_PROGRAM, (uint32_t)c->level);
}

static void choose_where_sound_goes(struct streams_area *a, const struct control *c) {
    (void)a;
    (c->id == SOUND_OUTPUT ? choose_the_output : choose_the_input)(c->chosen);
}

/* What setting a sound control does, by its id: ids `first` to `last`. One
 * that works in the area is passed over while there is none. */
static const struct sound_setter {
    uint32_t first, last;
    bool in_the_area;
    void (*set)(struct streams_area *a, const struct control *c);
} sound_setters[] = {
    {SOUND_OUTPUT, SOUND_INPUT, false, choose_where_sound_goes},
    {SOUND_EFFECT, SOUND_EFFECT, true, choose_the_effect},
    {SOUND_MASTER, SOUND_MASTER, true, set_the_master},
    {SOUND_EFFECT_RESET, SOUND_EFFECT_RESET, true, reset_the_effect},
    {SOUND_EFFECT_PARAM, SOUND_PROGRAM - 1u, true, set_the_effect_param},
    {SOUND_PROGRAM, SOUND_PROGRAM + STREAMS_SLOTS - 1u, true, set_a_program},
};

/* A sound control set: stored in the area, where soundd reads it within a
 * period. The output is soundd's own option: chosen, the server starts
 * again. The format has one choice, and nothing to set. */
static void sound_act(const struct control *c) {
    struct streams_area *a = sound_area();
    for (size_t i = 0; i < sizeof sound_setters / sizeof sound_setters[0]; i++) {
        const struct sound_setter *s = &sound_setters[i];
        if (c->id >= s->first && c->id <= s->last && (a != NULL || !s->in_the_area)) {
            s->set(a, c);
        }
    }
}

/* ── Date & Time: the time zone ────────────────────────────────────────── */

enum { TIME_ZONE = 1 };

/* The zone file there is now, as bytes (it holds zeros): how many. */
static size_t zone_file(uint8_t *out, size_t room) {
    FILE *f = fopen(TZFILE_PATH, "rb");
    size_t n = f != NULL ? fread(out, 1, room, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return n;
}

static uint32_t time_fill(struct control *out) {
    uint8_t file[TZFILE_BYTES];
    uint32_t n = 0, count = 0, now_in = tzfile_which(file, zone_file(file, sizeof file));
    const struct tz_zone *zones = tzfile_zones(&count);
    struct control *c = row(out, &n, CONTROL_SELECT, TIME_ZONE, "Time zone");
    char shown[48];
    time_t t = time(NULL);
    struct tm tm;
    for (uint32_t i = 0; i < count; i++) {
        option_add(c, zones[i].title, i == now_in);
    }
    localtime_r(&t, &tm);
    (void)strftime(shown, sizeof shown, "%A, %B %d, %H:%M %Z", &tm);
    fact_add(out, &n, FACT_NO_SHARE, "Here it is now", "%s", shown);
    return n;
}

/* Another zone chosen: its file written where every program reads it, and
 * this program's own clock set by it. The desktop sees the file change. */
static void time_act(const struct control *c) {
    uint8_t file[TZFILE_BYTES];
    uint32_t count = 0;
    const struct tz_zone *zones = tzfile_zones(&count);
    if (c->id == TIME_ZONE && c->chosen < count &&
        write_whole(TZFILE_PATH, (const char *)file, tzfile_make(&zones[c->chosen], file))) {
        desktop_zone_reload();
    }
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

/* ── Wi-Fi: the card, the networks heard, and how one is joined ────────── */

enum {
    WIFI_SWITCH = 1, WIFI_LIST, WIFI_PASSWORD, WIFI_JOIN, WIFI_BAND, WIFI_ADDRESS, WIFI_SCAN,
    WIFI_SPOT, WIFI_SPOT_NAME, WIFI_SPOT_PASSWORD, WIFI_SPOT_CHANNEL, WIFI_SPOT_GUARD
};

#define WIFI_TOOL "/sbin/wifid" /* keeps a network's key: the password is read from its standard input */
#define WIFI_LIST_LINES 5u
#define VIEW_REOPENED_S 5 /* a view not filled for this long was away: it is looked at afresh */

/* What the view shows and what the person has chosen in it and not joined
 * yet: kept here, since the rows are made anew every two seconds. */
static struct {
    struct wificonf conf;
    struct wifistat stat;
    char chosen[WIFI_NAME];
    char password[FACT_VALUE];
    char said[FACT_VALUE]; /* what the last press came to; "" when nothing is to be said */
    struct list_item item[WIFI_NETS];
    time_t filled;
    char spot_name[WIFI_NAME];      /* the hotspot's name as typed, before it is switched on */
    char spot_password[FACT_VALUE]; /* and its password: wiped once its key is kept */
} wifi;

void panes_wifi_choose(const char *name) {
    if (wifi_name_ok(name)) {
        snprintf(wifi.chosen, sizeof wifi.chosen, "%s", name);
    }
}

/* A file made, empty: its being there is the word. */
static void make_file(const char *path) {
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fclose(f);
    }
}

/* The settings and the service's status read; a fresh list of networks is
 * asked for when the view was away. */
static void wifi_read(void) {
    const char *text = text_of(WIFI_CONF_PATH);
    time_t now = time(NULL);
    wifi.conf = wificonf_parse(text, strlen(text));
    text = text_of(WIFI_STATUS_PATH);
    (void)wifistat_parse(text, strlen(text), &wifi.stat);
    if (now - wifi.filled > VIEW_REOPENED_S) {
        make_file(WIFI_SCAN_PATH);
    }
    wifi.filled = now;
}

/* The settings written for the service to follow; false when they could not be. */
static bool wifi_write(void) {
    char text[WIFI_CONF_BYTES];
    size_t n;
    wifi.conf.revision++;
    n = wificonf_format(&wifi.conf, text);
    return n != 0 && write_whole(WIFI_CONF_PATH, text, n);
}

/* The network chosen in the list, as it is heard now; NULL when none is
 * chosen or it is heard no longer. Its place in the list into *at. */
static const struct wifi_net *wifi_chosen(uint32_t *at) {
    for (uint32_t i = 0; i < wifi.stat.count; i++) {
        if (wifi.chosen[0] != '\0' && strcmp(wifi.stat.net[i].name, wifi.chosen) == 0) {
            *at = i;
            return &wifi.stat.net[i];
        }
    }
    *at = wifi.stat.count;
    return NULL;
}

/* The card, the switch and how things stand. */
static void wifi_card_rows(struct control *out, uint32_t *n) {
    char line[WIFI_LINE];
    struct control *c;
    if (wifi.stat.adapter) {
        fact_add(out, n, FACT_NO_SHARE, "Wi-Fi card", "USB Wi-Fi card (AIC8800), address %s", wifi.stat.address);
    } else if (strcmp(wifi.stat.state, "stopped") == 0) {
        fact_add(out, n, FACT_NO_SHARE, "Wi-Fi card", "Not looked for: the Wi-Fi service is not running.");
    } else {
        fact_add(out, n, FACT_NO_SHARE, "Wi-Fi card", "USB Wi-Fi card is not detected. Plug it in: it is found by itself.");
    }
    c = row(out, n, CONTROL_SWITCH, WIFI_SWITCH, "Wi-Fi");
    if (c != NULL) {
        c->level = wifi.stat.adapter && !wifi.conf.off ? 1 : 0;
    }
    wifistat_says(&wifi.stat, line);
    fact_add(out, n, FACT_NO_SHARE, "Status", "%s", wifi.said[0] != '\0' ? wifi.said : line);
}

/* The networks heard, the password's field and the button that joins. */
static void wifi_network_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_LIST, WIFI_LIST, "Networks");
    uint32_t at = 0;
    const struct wifi_net *chosen = wifi_chosen(&at);
    for (uint32_t i = 0; i < wifi.stat.count; i++) {
        wifistat_net_line(&wifi.stat, &wifi.stat.net[i], wifi.item[i].name, sizeof wifi.item[i].name);
        wifi.item[i].folder = false;
    }
    if (c != NULL) {
        c->item = wifi.item, c->items = wifi.conf.off || !wifi.stat.adapter ? 0 : wifi.stat.count;
        c->marked = true, c->chosen = at, c->lines = WIFI_LIST_LINES, c->item_icon = ICON_BROWSER;
        snprintf(c->value, sizeof c->value, "%s",
                 !wifi.stat.adapter ? "No Wi-Fi card." : (wifi.conf.off ? "Wi-Fi is off." : "Listening for networks..."));
    }
    c = row(out, n, CONTROL_FIELD, WIFI_PASSWORD, chosen != NULL && chosen->known ? "New password" : "Password");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%s", wifi.password);
        c->secret = true;
    }
    c = row(out, n, CONTROL_BUTTON, WIFI_JOIN, "Join");
    if (c != NULL && chosen != NULL) {
        snprintf(c->label, sizeof c->label, "Join %.32s", chosen->name);
    }
}

/* The card's configuration: the band, and how the address is got. */
static void wifi_setup_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_SELECT, WIFI_BAND, "Band");
    option_add(c, "Automatic (5 GHz preferred)", wifi.conf.band == WIFI_BAND_ANY);
    option_add(c, "5 GHz only", wifi.conf.band == WIFI_BAND_5);
    option_add(c, "2.4 GHz only", wifi.conf.band == WIFI_BAND_2G4);
    c = row(out, n, CONTROL_SELECT, WIFI_ADDRESS, "IP address");
    option_add(c, "This computer's own", wifi.conf.keep);
    option_add(c, "From the network (DHCP)", !wifi.conf.keep);
    (void)row(out, n, CONTROL_BUTTON, WIFI_SCAN, "Scan again");
}

/* The card as a hotspot (plan K11.6, P1.9): the switch, the network's name, its password and its channel.
 * With the switch on the card joins no network: it offers this one, and Internet sharing gives it to those who join. */
static void wifi_hotspot_rows(struct control *out, uint32_t *n) {
    static const char *const channels[] = {"Channel 1", "Channel 6", "Channel 11"};
    static const int32_t number[] = {1, 6, 11};
    struct control *c = row(out, n, CONTROL_SWITCH, WIFI_SPOT, "Make this computer a hotspot");
    if (c != NULL) {
        c->level = wifi.conf.hotspot ? 1 : 0;
    }
    c = row(out, n, CONTROL_FIELD, WIFI_SPOT_NAME, "Hotspot's name");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%s", wifi.spot_name[0] != '\0' ? wifi.spot_name : wifi.conf.hotspot_name);
    }
    c = row(out, n, CONTROL_SELECT, WIFI_SPOT_GUARD, "Way in");
    option_add(c, "A password (WPA2)", !wifi.conf.hotspot_portal);
    option_add(c, "RIO's welcome page, no password", wifi.conf.hotspot_portal);
    c = row(out, n, CONTROL_FIELD, WIFI_SPOT_PASSWORD, "Hotspot's password (WPA2)");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%s", wifi.spot_password);
        c->secret = true;
    }
    c = row(out, n, CONTROL_SELECT, WIFI_SPOT_CHANNEL, "Hotspot's channel");
    for (uint32_t i = 0; i < 3u; i++) {
        option_add(c, channels[i], wifi.conf.hotspot_channel == number[i] || (i == 1u && wifi.conf.hotspot_channel == 0));
    }
}

/* Rows from..n made dim: what they set is not there now. */
static void dim_from(struct control *out, uint32_t from, uint32_t n) {
    for (uint32_t i = from; i < n; i++) {
        out[i].dim = true;
    }
}

static uint32_t wifi_fill(struct control *out) {
    uint32_t n = 0;
    wifi_read();
    wifi_card_rows(out, &n);
    wifi_network_rows(out, &n);
    wifi_setup_rows(out, &n);
    wifi_hotspot_rows(out, &n);
    if (!wifi.stat.adapter) {
        dim_from(out, 1, n); /* all but the line that says the card is not there */
    }
    return n;
}

/* A program run with `text` and a line's end as its standard input, and
 * waited for: true when it ended well. The program is started itself: no
 * shell reads its arguments. */
static bool fed_to(char *const argv[], const char *text) {
    posix_spawn_file_actions_t from_the_pipe;
    int ends[2], status = 0;
    pid_t pid = 0;
    bool started = false;
    if (pipe(ends) != 0) {
        return false;
    }
    if (posix_spawn_file_actions_init(&from_the_pipe) == 0) {
        (void)posix_spawn_file_actions_adddup2(&from_the_pipe, ends[0], STDIN_FILENO);
        (void)posix_spawn_file_actions_addclose(&from_the_pipe, ends[1]);
        started = posix_spawn(&pid, argv[0], &from_the_pipe, NULL, argv, environ) == 0;
        (void)posix_spawn_file_actions_destroy(&from_the_pipe);
    }
    close(ends[0]);
    if (started) {
        started = write(ends[1], text, strlen(text)) == (ssize_t)strlen(text) && write(ends[1], "\n", 1) == 1;
    }
    close(ends[1]);
    return pid != 0 && waitpid(pid, &status, 0) == pid && started && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* The typed password made into the network's key and kept by the service's
 * own tool; the password is then wiped here, and was written nowhere.
 * NULL, or what is wrong. */
static const char *wifi_keep_password(const char *network) {
    char *const argv[] = {(char *)WIFI_TOOL, (char *)"-password", (char *)network, NULL};
    size_t typed = strlen(wifi.password);
    bool kept = typed >= 8u && typed <= 63u && fed_to(argv, wifi.password);
    explicit_bzero(wifi.password, sizeof wifi.password);
    if (typed < 8u || typed > 63u) {
        return "A Wi-Fi password is 8 to 63 characters.";
    }
    return kept ? NULL : "The password could not be kept. Nothing was changed.";
}

/* Join: the chosen network, with the password typed or the key kept. */
static const char *wifi_join(void) {
    uint32_t at = 0;
    const struct wifi_net *net = wifi_chosen(&at);
    const char *fault = NULL;
    if (net == NULL) {
        return "Choose a network in the list first.";
    }
    if (!net->wpa2) {
        return "This network is not guarded by WPA2 with a password: it cannot be joined yet.";
    }
    if (wifi.password[0] != '\0') {
        fault = wifi_keep_password(net->name);
    } else if (!net->known) {
        fault = "Type this network's password first.";
    }
    if (fault != NULL) {
        return fault;
    }
    snprintf(wifi.conf.network, sizeof wifi.conf.network, "%s", net->name);
    wifi.conf.off = false;
    return wifi_write() ? NULL : "The setting could not be saved.";
}

/* A setting changed and written at once: the service follows it. */
static const char *wifi_set(const struct control *c) {
    switch (c->id) {
    case WIFI_SWITCH:
        wifi.conf.off = c->level == 0;
        break;
    case WIFI_BAND:
        wifi.conf.band = c->chosen == 1u ? WIFI_BAND_5 : (c->chosen == 2u ? WIFI_BAND_2G4 : WIFI_BAND_ANY);
        break;
    default:
        wifi.conf.keep = c->chosen == 0u;
        break;
    }
    return wifi_write() ? NULL : "The setting could not be saved.";
}

static bool policy_apply(void);

/* Internet sharing set to give the Internet to the hotspot, from the wired port that has it, and put in force
 * (the Wi-Fi service does that again once the hotspot is up: before that the kernel has nowhere to share to). */
static void share_to_the_hotspot(void) {
    char text[POLICY_BYTES];
    const char *was = text_of(SHARING_CONF_PATH);
    struct sharingconf share = sharingconf_parse(was, strlen(was));
    if (share.input[0] == '\0' || strcmp(share.input, "wlan0") == 0) {
        snprintf(share.input, sizeof share.input, "eth0"); /* unless another port was chosen in Internet Sharing */
    }
    share.on = true, share.outputs = 1;
    snprintf(share.output[0], sizeof share.output[0], "wlan0");
    if (write_whole(SHARING_CONF_PATH, text, sharingconf_format(&share, text))) {
        (void)policy_apply();
    }
}

/* The hotspot switched on: its name and password are needed first; then the settings are written and Internet
 * sharing pointed at it. NULL, or what is wrong. */
static const char *wifi_hotspot_on(void) {
    char *const argv[] = {(char *)WIFI_TOOL, (char *)"-password", wifi.conf.hotspot_name, NULL};
    size_t typed = strlen(wifi.spot_password);
    bool kept = false;
    if (wifi.spot_name[0] != '\0') {
        snprintf(wifi.conf.hotspot_name, sizeof wifi.conf.hotspot_name, "%s", wifi.spot_name);
    }
    if (!wifi_name_ok(wifi.conf.hotspot_name)) {
        return "Give the hotspot a name first.";
    }
    if (typed != 0u) {
        kept = typed >= 8u && typed <= 63u && fed_to(argv, wifi.spot_password);
        explicit_bzero(wifi.spot_password, sizeof wifi.spot_password);
        if (!kept) {
            return typed < 8u || typed > 63u ? "A hotspot's password is 8 to 63 characters." : "The password could not be kept.";
        }
    }
    wifi.conf.hotspot = true;
    share_to_the_hotspot();
    return wifi_write() ? NULL : "The setting could not be saved.";
}

/* One of the hotspot's rows changed; NULL, or what is wrong. */
static const char *wifi_hotspot_set(const struct control *c) {
    static const int32_t number[] = {1, 6, 11};
    switch (c->id) {
    case WIFI_SPOT_NAME:
        snprintf(wifi.spot_name, sizeof wifi.spot_name, "%.32s", c->value);
        return NULL;
    case WIFI_SPOT_PASSWORD:
        snprintf(wifi.spot_password, sizeof wifi.spot_password, "%.63s", c->value);
        return NULL;
    case WIFI_SPOT_CHANNEL:
        wifi.conf.hotspot_channel = number[c->chosen < 3u ? c->chosen : 1u];
        break;
    case WIFI_SPOT_GUARD:
        wifi.conf.hotspot_portal = c->chosen == 1u;
        break;
    default:
        if (c->level != 0) {
            return wifi_hotspot_on();
        }
        wifi.conf.hotspot = false;
        break;
    }
    return wifi_write() ? NULL : "The setting could not be saved.";
}

static void wifi_act(const struct control *c) {
    const char *fault = NULL;
    switch (c->id) {
    case WIFI_SPOT:
    case WIFI_SPOT_NAME:
    case WIFI_SPOT_PASSWORD:
    case WIFI_SPOT_CHANNEL:
    case WIFI_SPOT_GUARD:
        fault = wifi_hotspot_set(c);
        if (c->id == WIFI_SPOT_NAME || c->id == WIFI_SPOT_PASSWORD) {
            return; /* typing leaves what was said standing */
        }
        break;
    case WIFI_LIST:
        if (c->chosen < wifi.stat.count && strcmp(wifi.chosen, wifi.stat.net[c->chosen].name) != 0) {
            snprintf(wifi.chosen, sizeof wifi.chosen, "%s", wifi.stat.net[c->chosen].name);
            explicit_bzero(wifi.password, sizeof wifi.password);
        }
        break;
    case WIFI_PASSWORD:
        snprintf(wifi.password, sizeof wifi.password, "%s", c->value);
        return; /* typing leaves what was said standing */
    case WIFI_JOIN:
        fault = wifi_join();
        break;
    case WIFI_SCAN:
        make_file(WIFI_SCAN_PATH);
        break;
    default:
        fault = wifi_set(c);
        break;
    }
    snprintf(wifi.said, sizeof wifi.said, "%s", fault != NULL ? fault : "");
}

/* ── Bluetooth: the dongle, the devices found, and a search for them ───── */

enum { BT_SWITCH = 1, BT_LIST, BT_CONNECT, BT_SEARCH };

#define BT_LIST_LINES 6u

static struct {
    struct btstatus stat;
    char chosen[BTSTATUS_ADDRESS];
    struct list_item item[BTSTATUS_DEVICES];
    uint32_t told; /* commands given so far: each one's file has a name of its own */
} bt;

/* The device chosen in the list, as it is listed now; NULL when none is.
 * Its place in the list into *at. */
static const struct btstatus_device *bt_chosen(uint32_t *at) {
    for (uint32_t i = 0; i < bt.stat.count; i++) {
        if (bt.chosen[0] != '\0' && strcmp(bt.stat.device[i].address, bt.chosen) == 0) {
            *at = i;
            return &bt.stat.device[i];
        }
    }
    *at = bt.stat.count;
    return NULL;
}

/* How Bluetooth stands, in a line, into out. */
static void bt_says(char *out, size_t room) {
    if (!bt.stat.present) {
        snprintf(out, room, "USB Bluetooth dongle is not detected.");
    } else if (!bt.stat.enabled) {
        snprintf(out, room, "Bluetooth is off.");
    } else if (bt.stat.searching) {
        snprintf(out, room, "Searching for devices...");
    } else if (bt.stat.note[0] != '\0') {
        snprintf(out, room, "%s", bt.stat.note);
    } else {
        snprintf(out, room, "%u device%s found.", (unsigned)bt.stat.count, bt.stat.count == 1u ? "" : "s");
    }
}

/* The devices found, each with what is known of it. */
static void bt_list_row(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_LIST, BT_LIST, "Devices");
    uint32_t at = 0;
    (void)bt_chosen(&at);
    for (uint32_t i = 0; i < bt.stat.count; i++) {
        const struct btstatus_device *d = &bt.stat.device[i];
        snprintf(bt.item[i].name, sizeof bt.item[i].name, "%s%s", d->name, d->connected ? "  (connected)" : (d->paired ? "  (paired)" : ""));
        bt.item[i].folder = false;
    }
    if (c != NULL) {
        c->item = bt.item, c->items = bt.stat.enabled ? bt.stat.count : 0;
        c->marked = true, c->chosen = at, c->lines = BT_LIST_LINES, c->item_icon = ICON_APP;
        snprintf(c->value, sizeof c->value, "%s",
                 !bt.stat.present ? "No Bluetooth dongle." : !bt.stat.enabled ? "Bluetooth is off." : (bt.stat.searching ? "Searching for devices..." : "No devices found. Put the device into pairing mode and search again."));
    }
}

static uint32_t bluetooth_fill(struct control *out) {
    char line[FACT_VALUE];
    uint32_t n = 0, at = 0;
    struct control *c;
    const struct btstatus_device *chosen;
    (void)btstatus_parse(text_of(BTSTATUS_PATH), &bt.stat);
    chosen = bt_chosen(&at);
    if (bt.stat.present) {
        fact_add(out, &n, FACT_NO_SHARE, "Bluetooth dongle", "USB Bluetooth dongle, address %s", bt.stat.address);
    } else {
        fact_add(out, &n, FACT_NO_SHARE, "Bluetooth dongle", "USB Bluetooth dongle is not detected.");
    }
    c = row(out, &n, CONTROL_SWITCH, BT_SWITCH, "Bluetooth");
    if (c != NULL) {
        c->level = bt.stat.present && bt.stat.enabled ? 1 : 0;
    }
    bt_says(line, sizeof line);
    fact_add(out, &n, FACT_NO_SHARE, "Status", "%s", line);
    bt_list_row(out, &n);
    c = row(out, &n, CONTROL_BUTTON, BT_CONNECT, "Connect");
    if (c != NULL && chosen != NULL) {
        snprintf(c->label, sizeof c->label, "Connect %.30s", chosen->name);
    }
    if (c != NULL) {
        c->dim = chosen == NULL || chosen->connected;
    }
    (void)row(out, &n, CONTROL_BUTTON, BT_SEARCH, "Search devices");
    if (!bt.stat.present) {
        dim_from(out, 1, n);
    }
    return n;
}

/* One command for the Bluetooth service. */
static void bt_tell(const char *command) {
    (void)btstatus_tell(BTSTATUS_COMMANDS, 's', bt.told++, command);
}

static void bluetooth_act(const struct control *c) {
    char command[48];
    uint32_t at = 0;
    const struct btstatus_device *chosen = bt_chosen(&at);
    switch (c->id) {
    case BT_SWITCH:
        bt_tell(c->level != 0 ? "enable\n" : "disable\n");
        return;
    case BT_SEARCH:
        bt_tell("search\n");
        return;
    case BT_LIST:
        if (c->chosen < bt.stat.count) {
            snprintf(bt.chosen, sizeof bt.chosen, "%s", bt.stat.device[c->chosen].address);
        }
        return;
    default:
        if (chosen != NULL) {
            snprintf(command, sizeof command, "connect %s\n", chosen->address);
            bt_tell(command);
        }
        return;
    }
}

/* ── Game Controllers: the pads there are, and what each is doing ──────── */

static struct pad controllers[PADS_MAX];

void panes_pad(uint32_t n, const struct pad *p) {
    if (n < PADS_MAX) {
        controllers[n] = *p;
    }
}

static uint32_t controllers_fill(struct control *out) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < PADS_MAX; i++) {
        const struct pad *p = &controllers[i];
        if (!p->present) {
            continue;
        }
        fact_add(out, &n, FACT_NO_SHARE, p->name, "Xbox layout, by cable (USB %04x:%04x)", p->vendor, p->product);
        out[n++] = (struct control){.kind = CONTROL_PAD, .id = i, .pad = &p->state};
    }
    if (n == 0) {
        fact_add(out, &n, FACT_NO_SHARE, "", "No controller found. Plug in an Xbox controller by its cable.");
    } else {
        fact_add(out, &n, FACT_NO_SHARE, "", "Press a button or move a stick: it lights up here.");
    }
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

/* ── Internet Sharing: one interface the Internet comes from, others it goes to ── */

enum { SHARE_SWITCH = 1, SHARE_INPUT, SHARE_OUTPUT }; /* SHARE_OUTPUT + i: the kernel's i-th interface */

#define POLICY_TOOL "/sbin/rio-network" /* puts the two files in force: `rio-network policy` */

static struct {
    struct sharingconf conf;
    struct sharingstat stat;
    char said[FACT_VALUE];
} sharing;

static void sharing_read(void) {
    const char *text = text_of(SHARING_CONF_PATH);
    sharing.conf = sharingconf_parse(text, strlen(text));
    text = text_of(SHARING_PROC_PATH);
    sharing.stat = sharingstat_parse(text, strlen(text));
    if (sharing.conf.input[0] == '\0' && sharing.stat.links != 0) {
        /* nothing chosen yet: the first interface, as the choice shows */
        snprintf(sharing.conf.input, sizeof sharing.conf.input, "%s", sharing.stat.link[0]);
        (void)sharingconf_set_output(&sharing.conf, sharing.conf.input, false);
    }
}

/* The two files put in force by the tool that does it at each start. */
static bool policy_apply(void) {
    char *argv[] = {POLICY_TOOL, "policy", NULL};
    return run_tool(argv, true);
}

/* The choice of where the Internet comes from, and a switch for each other
 * interface. The Wi-Fi card cannot be shared to yet: it is no access point. */
static void sharing_choice_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_SELECT, SHARE_INPUT, "Internet comes from");
    char title[OPTION_TEXT], label[FACT_LABEL];
    for (uint32_t i = 0; i < sharing.stat.links; i++) {
        policy_link_title(sharing.stat.link[i], title, sizeof title);
        option_add(c, title, strcmp(sharing.stat.link[i], sharing.conf.input) == 0);
    }
    for (uint32_t i = 0; i < sharing.stat.links; i++) {
        const char *name = sharing.stat.link[i];
        if (strcmp(name, sharing.conf.input) == 0) {
            continue;
        }
        policy_link_title(name, title, sizeof title);
        snprintf(label, sizeof label, "Share to %.30s", title);
        c = row(out, n, CONTROL_SWITCH, SHARE_OUTPUT + i, label);
        if (c != NULL) {
            c->level = sharingconf_shares_to(&sharing.conf, name) ? 1 : 0;
            c->dim = strncmp(name, "wlan", 4) == 0;
        }
    }
}

/* What the kernel says of it now: each shared interface and what passes. */
static void sharing_status_rows(struct control *out, uint32_t *n) {
    char title[OPTION_TEXT];
    if (sharing.said[0] != '\0') {
        fact_add(out, n, FACT_NO_SHARE, "Status", "%s", sharing.said);
    } else {
        fact_add(out, n, FACT_NO_SHARE, "Status", "%s", sharing.stat.on ? "Sharing" : "Not sharing");
    }
    for (uint32_t i = 0; sharing.stat.on && i < sharing.stat.outputs; i++) {
        const struct sharing_output *o = &sharing.stat.output[i];
        policy_link_title(o->name, title, sizeof title);
        fact_add(out, n, FACT_NO_SHARE, title, "%s, %s, %u computer%s given an address", o->address,
                 o->link ? "cable in" : "no cable", o->computers, o->computers == 1 ? "" : "s");
    }
    if (sharing.stat.on) {
        fact_add(out, n, FACT_NO_SHARE, "Passing", "%u conversations now; %llu packets out, %llu in",
                 sharing.stat.conversations, (unsigned long long)sharing.stat.passed_out,
                 (unsigned long long)sharing.stat.passed_in);
    }
    fact_add(out, n, FACT_NO_SHARE, "Wi-Fi as an output", "Not yet: the Wi-Fi card cannot be an access point so far.");
}

static uint32_t sharing_fill(struct control *out) {
    uint32_t n = 0;
    struct control *c;
    sharing_read();
    if (!sharing.stat.known) {
        fact_add(out, &n, FACT_NO_SHARE, "Internet sharing", "This system cannot share its connection.");
        return n;
    }
    c = row(out, &n, CONTROL_SWITCH, SHARE_SWITCH, "Internet sharing");
    if (c != NULL) {
        c->level = sharing.conf.on ? 1 : 0;
    }
    sharing_choice_rows(out, &n);
    sharing_status_rows(out, &n);
    return n;
}

/* The setting changed as the row says; false for a row that changes none. */
static bool sharing_change(const struct control *c) {
    if (c->id == SHARE_SWITCH) {
        sharing.conf.on = c->level != 0;
    } else if (c->id == SHARE_INPUT && c->chosen < sharing.stat.links) {
        snprintf(sharing.conf.input, sizeof sharing.conf.input, "%s", sharing.stat.link[c->chosen]);
        (void)sharingconf_set_output(&sharing.conf, sharing.conf.input, false);
    } else if (c->id >= SHARE_OUTPUT && c->id - SHARE_OUTPUT < sharing.stat.links) {
        (void)sharingconf_set_output(&sharing.conf, sharing.stat.link[c->id - SHARE_OUTPUT], c->level != 0);
    } else {
        return false;
    }
    return true;
}

/* The settings kept and put in force; what went wrong, or NULL. Sharing
 * that cannot be on is kept off, so the next start does not try it. */
static const char *sharing_put_in_force(void) {
    char text[POLICY_BYTES];
    const char *fault = sharing.conf.on ? sharingconf_fault(&sharing.conf) : NULL;
    bool wanted = sharing.conf.on && fault == NULL;
    sharing.conf.on = wanted;
    if (!write_whole(SHARING_CONF_PATH, text, sharingconf_format(&sharing.conf, text))) {
        return "The setting could not be saved.";
    }
    (void)policy_apply();
    sharing_read();
    if (wanted && !sharing.stat.on) {
        sharing.conf.on = false;
        (void)write_whole(SHARING_CONF_PATH, text, sharingconf_format(&sharing.conf, text));
        return "Not switched on: an interface to share to is on a network that already gives out addresses. "
               "Plug the other computer straight into it.";
    }
    return fault;
}

static void sharing_act(const struct control *c) {
    const char *fault;
    sharing_read();
    if (!sharing_change(c)) {
        return;
    }
    fault = sharing_put_in_force();
    snprintf(sharing.said, sizeof sharing.said, "%s", fault != NULL ? fault : "");
}

/* ── Firewall: what may come in from the network ──────────────────────── */

enum { FW_SWITCH = 1, FW_PING, FW_LIST, FW_REMOVE, FW_PROTOCOL, FW_PORT, FW_OPEN };

static struct {
    struct firewallconf conf;
    struct list_item item[POLICY_RULES];
    uint32_t chosen; /* the rule picked in the list; past the last: none */
    bool udp;        /* the protocol of the port being typed */
    char typed[16];
    char said[FACT_VALUE];
} firewall = {.chosen = POLICY_RULES};

static void firewall_read(void) {
    const char *text = text_of(FIREWALL_CONF_PATH);
    firewall.conf = firewallconf_parse(text, strlen(text));
    if (firewall.chosen >= firewall.conf.rules) {
        firewall.chosen = firewall.conf.rules;
    }
}

/* The open ports as a list, and the button that closes the one picked. */
static void firewall_rule_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_LIST, FW_LIST, "Open ports");
    for (uint32_t i = 0; i < firewall.conf.rules; i++) {
        fwrule_line(&firewall.conf.rule[i], firewall.item[i].name, sizeof firewall.item[i].name);
        firewall.item[i].folder = false;
    }
    if (c != NULL) {
        c->item = firewall.item, c->items = firewall.conf.rules;
        c->marked = true, c->chosen = firewall.chosen, c->lines = 5, c->item_icon = ICON_BROWSER;
        snprintf(c->value, sizeof c->value, "No port is open.");
    }
    c = row(out, n, CONTROL_BUTTON, FW_REMOVE, "Close the chosen port");
    if (c != NULL) {
        c->dim = firewall.chosen >= firewall.conf.rules;
    }
}

/* A port to open: its protocol, its number or range, and the button. */
static void firewall_new_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_SELECT, FW_PROTOCOL, "Protocol");
    option_add(c, "TCP", !firewall.udp);
    option_add(c, "UDP", firewall.udp);
    c = row(out, n, CONTROL_FIELD, FW_PORT, "Port or range");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%s", firewall.typed);
    }
    (void)row(out, n, CONTROL_BUTTON, FW_OPEN, "Open this port");
}

static uint32_t firewall_fill(struct control *out) {
    uint32_t n = 0;
    const char *kernel;
    struct control *c;
    firewall_read();
    kernel = text_of(FIREWALL_PROC_PATH);
    if (kernel[0] == '\0') {
        fact_add(out, &n, FACT_NO_SHARE, "Firewall", "This system has no firewall.");
        return n;
    }
    c = row(out, &n, CONTROL_SWITCH, FW_SWITCH, "Firewall");
    if (c != NULL) {
        c->level = firewall.conf.on ? 1 : 0;
    }
    c = row(out, &n, CONTROL_SWITCH, FW_PING, "Answer ping");
    if (c != NULL) {
        c->level = firewall.conf.ping ? 1 : 0;
    }
    fact_add(out, &n, FACT_NO_SHARE, "Status", "%s",
             firewall.said[0] != '\0' ? firewall.said
                                      : (firewall.conf.on ? "On: only the open ports answer from the network."
                                                          : "Off: every port a program listens on answers."));
    firewall_rule_rows(out, &n);
    firewall_new_rows(out, &n);
    fact_add(out, &n, FACT_NO_SHARE, "Turned away", "%llu packets since this start", (unsigned long long)firewall_refused(kernel));
    return n;
}

/* The port typed added to the open ones; what is wrong with it, or NULL. */
static const char *firewall_open_typed(void) {
    struct fwrule rule = {.udp = firewall.udp};
    if (!fwrule_typed(firewall.typed, &rule)) {
        return "A port is a number from 1 to 65535, or a range like 5000-5010.";
    }
    if (!firewallconf_add(&firewall.conf, &rule)) {
        return "No room for another open port.";
    }
    firewall.typed[0] = '\0';
    return NULL;
}

/* The settings changed as the row says; what is wrong, or NULL. */
static const char *firewall_change(const struct control *c) {
    switch (c->id) {
    case FW_SWITCH:
        firewall.conf.on = c->level != 0;
        break;
    case FW_PING:
        firewall.conf.ping = c->level != 0;
        break;
    case FW_REMOVE:
        firewallconf_remove(&firewall.conf, firewall.chosen);
        firewall.chosen = POLICY_RULES;
        break;
    case FW_OPEN:
        return firewall_open_typed();
    default:
        break;
    }
    return NULL;
}

static void firewall_act(const struct control *c) {
    char text[POLICY_BYTES];
    const char *fault;
    firewall_read();
    if (c->id == FW_LIST || c->id == FW_PROTOCOL || c->id == FW_PORT) {
        firewall.chosen = c->id == FW_LIST ? c->chosen : firewall.chosen;
        firewall.udp = c->id == FW_PROTOCOL ? c->chosen == 1u : firewall.udp;
        if (c->id == FW_PORT) {
            snprintf(firewall.typed, sizeof firewall.typed, "%.15s", c->value);
        }
        return; /* choosing and typing change nothing yet */
    }
    fault = firewall_change(c);
    if (fault == NULL && !write_whole(FIREWALL_CONF_PATH, text, firewallconf_format(&firewall.conf, text))) {
        fault = "The setting could not be saved.";
    }
    if (fault == NULL && !policy_apply()) {
        fault = "Saved, but it could not be put in force now.";
    }
    snprintf(firewall.said, sizeof firewall.said, "%s", fault != NULL ? fault : "");
}

/* ── Printers: the print service's printers ───────────────────────────── */

enum { PRINT_LIST = 1, PRINT_DEFAULT, PRINT_REMOVE, PRINT_TEST, PRINT_NAME, PRINT_ADDRESS, PRINT_ADD };

#define LPADMIN_TOOL "/usr/bin/lpadmin"
#define LP_TOOL "/usr/bin/lp"
#define TEST_PAGE_PATH "/tmp/rio-test-page.png"
#define TEST_PAGE_W 620 /* A4 at 75 dots an inch */
#define TEST_PAGE_H 877

static struct {
    struct printersconf conf;
    struct list_item item[PRINTERS_MOST];
    uint32_t chosen; /* the printer picked in the list; past the last: none */
    char name[PRINTER_NAME];
    char address[PRINTER_ADDRESS];
    char said[FACT_VALUE];
} printers = {.chosen = PRINTERS_MOST};

static void printers_read(void) {
    const char *text = text_of(PRINTERS_CONF_PATH);
    printers.conf = printersconf_parse(text, strlen(text));
    if (printers.chosen >= printers.conf.printers) {
        printers.chosen = printers.conf.printers;
    }
}

/* The printers as a list (the default one marked), and what can be done with the one picked. */
static void printers_list_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_LIST, PRINT_LIST, "Printers");
    bool none = printers.chosen >= printers.conf.printers;
    for (uint32_t i = 0; i < printers.conf.printers; i++) {
        const struct printer *p = &printers.conf.printer[i];
        bool is_default = strcmp(p->name, printers.conf.chosen) == 0;
        snprintf(printers.item[i].name, sizeof printers.item[i].name, "%.40s%s   %.40s", p->name, is_default ? " (default)" : "", p->address);
        printers.item[i].folder = false;
    }
    if (c != NULL) {
        c->item = printers.item, c->items = printers.conf.printers;
        c->marked = true, c->chosen = printers.chosen, c->lines = 4, c->item_icon = ICON_APP;
        snprintf(c->value, sizeof c->value, "No printer has been added.");
    }
    c = row(out, n, CONTROL_BUTTON, PRINT_TEST, "Print a test page");
    c != NULL ? (void)(c->dim = none) : (void)0;
    c = row(out, n, CONTROL_BUTTON, PRINT_DEFAULT, "Make it the default");
    c != NULL ? (void)(c->dim = none) : (void)0;
    c = row(out, n, CONTROL_BUTTON, PRINT_REMOVE, "Remove the chosen printer");
    c != NULL ? (void)(c->dim = none) : (void)0;
}

/* A printer to add: what to call it, where it is, and the button. */
static void printers_new_rows(struct control *out, uint32_t *n) {
    struct control *c = row(out, n, CONTROL_FIELD, PRINT_NAME, "New printer's name");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%.30s", printers.name);
    }
    c = row(out, n, CONTROL_FIELD, PRINT_ADDRESS, "Its address");
    if (c != NULL) {
        snprintf(c->value, sizeof c->value, "%.30s", printers.address);
    }
    (void)row(out, n, CONTROL_BUTTON, PRINT_ADD, "Add this printer");
}

static uint32_t printers_fill(struct control *out) {
    uint32_t n = 0;
    printers_read();
    fact_add(out, &n, FACT_NO_SHARE, "Printing", "%s",
             printers.said[0] != '\0' ? printers.said : "Network printers that need no driver (IPP Everywhere, AirPrint).");
    printers_list_rows(out, &n);
    printers_new_rows(out, &n);
    fact_add(out, &n, FACT_NO_SHARE, "Address", "%s", "The printer's network address, such as 192.168.1.50");
    return n;
}

/* A test page made and kept as a picture: a frame, six bars of colour and a ramp of greys. */
static bool make_the_test_page(void) {
    static const uint8_t bar[6][3] = {{0, 174, 239}, {236, 0, 140}, {255, 242, 0}, {0, 0, 0}, {230, 60, 40}, {40, 160, 70}};
    struct canvas page = {calloc((size_t)TEST_PAGE_W * TEST_PAGE_H, sizeof(uint32_t)), TEST_PAGE_W, TEST_PAGE_H, TEST_PAGE_W};
    bool saved;
    if (page.px == NULL) {
        return false;
    }
    canvas_fill(&page, (struct canvas_rect){0, 0, TEST_PAGE_W, TEST_PAGE_H}, canvas_rgba(255, 255, 255, 255));
    canvas_fill(&page, (struct canvas_rect){40, 40, TEST_PAGE_W - 80, 4}, canvas_rgba(0, 0, 0, 255));
    canvas_fill(&page, (struct canvas_rect){40, TEST_PAGE_H - 44, TEST_PAGE_W - 80, 4}, canvas_rgba(0, 0, 0, 255));
    for (int32_t i = 0; i < 6; i++) {
        canvas_fill(&page, (struct canvas_rect){60 + i * 84, 120, 76, 220}, canvas_rgba(bar[i][0], bar[i][1], bar[i][2], 255));
    }
    for (int32_t i = 0; i < 16; i++) {
        uint8_t grey = (uint8_t)(i * 17);
        canvas_fill(&page, (struct canvas_rect){60 + i * 31, 420, 31, 120}, canvas_rgba(grey, grey, grey, 255));
    }
    saved = png_save(&page, TEST_PAGE_PATH) == 0;
    free(page.px);
    return saved;
}

/* What the buttons about the chosen printer do; what is wrong, or NULL. */
static const char *printers_do(uint32_t id, const char *name) {
    char chosen[PRINTER_NAME];
    char *make_default[] = {LPADMIN_TOOL, "-d", chosen, NULL}, *remove_it[] = {LPADMIN_TOOL, "-x", chosen, NULL};
    char *test[] = {LP_TOOL, "-d", chosen, "-t", "Test page", TEST_PAGE_PATH, NULL};
    snprintf(chosen, sizeof chosen, "%s", name);
    switch (id) {
    case PRINT_DEFAULT:
        return run_tool(make_default, true) ? NULL : "The default could not be changed.";
    case PRINT_REMOVE:
        printers.chosen = PRINTERS_MOST;
        return run_tool(remove_it, true) ? NULL : "The printer could not be removed.";
    default:
        if (!make_the_test_page()) {
            return "The test page could not be made.";
        }
        return run_tool(test, true) ? "The test page was sent to the printer." : "The print service did not take the test page.";
    }
}

/* The printer typed in the two fields added; what is wrong, or NULL. */
static const char *printers_add(void) {
    char address[PRINTER_ADDRESS];
    char *add[] = {LPADMIN_TOOL, "-p", printers.name, "-v", address, NULL};
    if (!printersconf_name_ok(printers.name)) {
        return "Give the printer a name of letters, digits, - or _.";
    }
    if (!printersconf_address(printers.address, address)) {
        return "Give the printer's address, such as 192.168.1.50.";
    }
    if (!run_tool(add, true)) {
        return "The print service did not take the printer (is it running?).";
    }
    printers.name[0] = '\0', printers.address[0] = '\0';
    return NULL;
}

static void printers_act(const struct control *c) {
    const char *fault = NULL;
    printers_read();
    switch (c->id) {
    case PRINT_LIST:
        printers.chosen = c->chosen;
        return;
    case PRINT_NAME:
        snprintf(printers.name, sizeof printers.name, "%.63s", c->value);
        return;
    case PRINT_ADDRESS:
        snprintf(printers.address, sizeof printers.address, "%.127s", c->value);
        return;
    case PRINT_ADD:
        fault = printers_add();
        break;
    default:
        if (printers.chosen < printers.conf.printers) {
            fault = printers_do(c->id, printers.conf.printer[printers.chosen].name);
        }
        break;
    }
    snprintf(printers.said, sizeof printers.said, "%s", fault != NULL ? fault : "");
}

/* ── Hardware: every device of this computer, by kind ─────────────────── */

#define HW_FILE_ROOM 4096u
#define HW_LIST_LINES 13u

static struct {
    char cpuinfo[HW_FILE_ROOM], meminfo[HW_FILE_ROOM], display[1024], disks[HW_FILE_ROOM];
    char netdev[HW_FILE_ROOM], usb[HW_FILE_ROOM], sensors[1024], devices[2048];
    struct hw_line line[HW_LINES];
    struct list_item item[HW_LINES];
} hw;

/* A file's text kept in `out` ("" when it cannot be read). */
static void keep_text(const char *path, char *out, size_t room) {
    const char *text = text_of(path);
    size_t n = strlen(text) < room - 1u ? strlen(text) : room - 1u;
    memcpy(out, text, n);
    out[n] = '\0';
}

/* The names in /dev, a space between each. */
static void device_names(char *out, size_t room) {
    DIR *dir = opendir("/dev");
    struct dirent *e;
    size_t at = 0;
    out[0] = '\0';
    while (dir != NULL && (e = readdir(dir)) != NULL) {
        if (e->d_name[0] != '.' && at + strlen(e->d_name) + 2 < room) {
            at += (size_t)snprintf(out + at, room - at, "%s ", e->d_name);
        }
    }
    if (dir != NULL) {
        closedir(dir);
    }
}

static void hardware_read(void) {
    keep_text("/proc/cpuinfo", hw.cpuinfo, sizeof hw.cpuinfo);
    keep_text("/proc/meminfo", hw.meminfo, sizeof hw.meminfo);
    keep_text("/proc/display", hw.display, sizeof hw.display);
    keep_text("/proc/disks", hw.disks, sizeof hw.disks);
    keep_text("/proc/net/dev", hw.netdev, sizeof hw.netdev);
    keep_text("/proc/usb", hw.usb, sizeof hw.usb);
    keep_text("/proc/sensors", hw.sensors, sizeof hw.sensors);
    device_names(hw.devices, sizeof hw.devices);
}

static uint32_t hardware_fill(struct control *out) {
    struct hw_sources from = {hw.cpuinfo, hw.meminfo, hw.display, hw.disks, hw.netdev, hw.usb, hw.sensors, hw.devices};
    uint32_t n = 0, lines;
    struct control *c;
    hardware_read();
    lines = hardware_list(&from, hw.line);
    for (uint32_t i = 0; i < lines; i++) {
        snprintf(hw.item[i].name, sizeof hw.item[i].name, "%s", hw.line[i].text);
        hw.item[i].folder = hw.line[i].heading;
    }
    c = row(out, &n, CONTROL_LIST, 0, "Devices");
    if (c != NULL) {
        c->item = hw.item, c->items = lines, c->lines = HW_LIST_LINES, c->item_icon = ICON_APP;
        c->chosen = lines;
        snprintf(c->value, sizeof c->value, "Nothing is known of this computer's devices.");
    }
    fact_add(out, &n, FACT_NO_SHARE, "Found", "%u devices; USB devices appear and go as they are plugged", hardware_count(hw.line, lines));
    return n;
}

/* ── GPIO: the 40-pin header, a pin at a time ─────────────────────────── */

enum { GPIO_LIST = 1, GPIO_HIGH, GPIO_LOW, GPIO_FREE, GPIO_LISTEN_KIND, GPIO_LISTEN_SET, GPIO_LISTEN_GO };

/* What a listener reads: a serial line on the chosen pin, a clocked line
 * on three pins, or the real SPI bus. */
enum listen_kind { LISTEN_SERIAL, LISTEN_CLOCKED, LISTEN_BUS };

#define GPIO_TOOL "/usr/bin/gpio"
#define LISTEN_OUT "/tmp/rio-gpio-listen.out" /* what the listener heard, read back here */
#define LISTEN_SHOWN 4u                       /* its last lines shown */
#define LISTEN_SECONDS "10"

#define GPIO_LIST_LINES 10u

static struct {
    int pads; /* the library's descriptor, kept while the program runs: what it drives stays driven */
    bool tried;
    struct gpio_header header;
    struct list_item item[GPIO_POSITIONS];
    uint32_t chosen; /* a header position from 0; GPIO_POSITIONS: none */
    char said[FACT_VALUE];
    enum listen_kind listen;
    char serial_speed[12];  /* baud, as typed */
    char clocked_pads[24];  /* "clock data select", as typed */
} gpio = {.pads = -1, .chosen = GPIO_POSITIONS, .serial_speed = "9600", .clocked_pads = "61 44 36"};

/* A position as a line of the list: "40  GPIO44   output, high". */
static void gpio_line(uint32_t i, char *out, size_t room) {
    static const char *const state[] = {"as the board set it", "input", "output"};
    const struct gpio_position *p = &gpio.header.position[i];
    char name[12];
    gpio_position_name(p, name, sizeof name);
    if (p->pad == GPIO_NO_PAD) {
        snprintf(out, room, "%2u   %s", i + 1u, name);
    } else if (p->kind == GPIO_KIND_CONSOLE) {
        snprintf(out, room, "%2u   %-7s %s: the serial console, not to be taken", i + 1u, name, p->role);
    } else {
        snprintf(out, room, "%2u   %-7s %s, reads %s%s%s", i + 1u, name, state[p->state % 3u], p->level ? "high" : "low",
                 p->role[0] != '\0' ? "   " : "", p->role);
    }
}

static bool gpio_ready(void) {
    if (gpio.pads < 0 && !gpio.tried) {
        gpio.pads = gpio_open();
        gpio.tried = true;
    }
    return gpio.pads >= 0 && gpio_read_header(gpio.pads, &gpio.header) == 0;
}

/* The position chosen when it is a pad a program may take; NULL otherwise. */
static const struct gpio_position *gpio_chosen(void) {
    const struct gpio_position *p = gpio.chosen < GPIO_POSITIONS ? &gpio.header.position[gpio.chosen] : NULL;
    return p != NULL && p->kind == GPIO_KIND_PAD ? p : NULL;
}

static void gpio_button(struct control *out, uint32_t *n, uint32_t id, const char *label) {
    struct control *c = row(out, n, CONTROL_BUTTON, id, label);
    if (c != NULL) {
        c->dim = gpio_chosen() == NULL;
    }
}

/* The listener's rows: what to listen to, its setting, the button, and the
 * last lines it heard. */
static void gpio_listen_rows(struct control *out, uint32_t *n) {
    static const char *const setting[] = {"Speed (baud)", "Pads: clock data select", "Bytes to clock"};
    struct control *c = row(out, n, CONTROL_SELECT, GPIO_LISTEN_KIND, "Listen to");
    char heard[LISTEN_SHOWN][FACT_VALUE] = {{0}};
    const char *text = text_of(LISTEN_OUT);
    uint32_t lines = 0;
    option_add(c, "A serial line (UART) on the chosen pin", gpio.listen == LISTEN_SERIAL);
    option_add(c, "A clocked line (SPI) on three pins", gpio.listen == LISTEN_CLOCKED);
    option_add(c, "The SPI bus (positions 19, 21, 23, 24)", gpio.listen == LISTEN_BUS);
    if (gpio.listen != LISTEN_BUS) {
        field_add(out, n, GPIO_LISTEN_SET, setting[gpio.listen], gpio.listen == LISTEN_SERIAL ? gpio.serial_speed : gpio.clocked_pads);
    }
    (void)row(out, n, CONTROL_BUTTON, GPIO_LISTEN_GO, gpio.listen == LISTEN_BUS ? "Read 16 bytes" : "Listen for " LISTEN_SECONDS " seconds");
    for (const char *end; (end = strchr(text, '\n')) != NULL; text = end + 1) {
        snprintf(heard[lines++ % LISTEN_SHOWN], FACT_VALUE, "%.*s", (int)(end - text), text);
    }
    for (uint32_t i = 0; i < LISTEN_SHOWN && i < lines; i++) {
        fact_add(out, n, FACT_NO_SHARE, i == 0 ? "Heard" : "", "%s", heard[(lines > LISTEN_SHOWN ? lines + i : i) % LISTEN_SHOWN]);
    }
}

/* A program started with what it prints going to `path` (made anew); not
 * waited for. False when it could not be started. */
static bool run_into_file(char *const argv[], const char *path) {
    posix_spawn_file_actions_t to_the_file;
    pid_t pid = 0;
    bool started = false;
    if (posix_spawn_file_actions_init(&to_the_file) != 0) {
        return false;
    }
    if (posix_spawn_file_actions_addopen(&to_the_file, STDOUT_FILENO, path, O_WRONLY | O_CREAT | O_TRUNC, 0600) == 0 &&
        posix_spawn_file_actions_adddup2(&to_the_file, STDOUT_FILENO, STDERR_FILENO) == 0) {
        started = posix_spawn(&pid, argv[0], &to_the_file, NULL, argv, environ) == 0;
    }
    (void)posix_spawn_file_actions_destroy(&to_the_file);
    return started;
}

/* The listener started as the rows say; what is wrong, or NULL. */
static const char *gpio_listen_start(void) {
    const struct gpio_position *p = gpio_chosen();
    char pad[8], clock[8] = "", data[8] = "", select[8] = "255";
    char *serial[] = {GPIO_TOOL, "listen", "uart", pad, gpio.serial_speed, LISTEN_SECONDS, NULL};
    char *clocked[] = {GPIO_TOOL, "listen", "spi", clock, data, select, LISTEN_SECONDS, NULL};
    char *bus[] = {GPIO_TOOL, "spi", "16", NULL};
    char **argv = gpio.listen == LISTEN_SERIAL ? serial : (gpio.listen == LISTEN_CLOCKED ? clocked : bus);
    if (gpio.listen == LISTEN_SERIAL && (p == NULL || atoi(gpio.serial_speed) <= 0)) {
        return "Choose a pin in the list and give a speed, such as 9600.";
    }
    if (gpio.listen == LISTEN_CLOCKED && sscanf(gpio.clocked_pads, "%7[0-9] %7[0-9] %7[0-9]", clock, data, select) < 2) {
        return "Give the pads' numbers: clock, data, and select (or leave select out).";
    }
    snprintf(pad, sizeof pad, "%u", p != NULL ? p->pad : 0u);
    return run_into_file(argv, LISTEN_OUT) ? NULL : "The listener could not be started.";
}

static uint32_t gpio_fill(struct control *out) {
    uint32_t n = 0;
    struct control *c;
    if (!gpio_ready()) {
        fact_add(out, &n, FACT_NO_SHARE, "GPIO", "This system does not offer the header's pins.");
        return n;
    }
    for (uint32_t i = 0; i < GPIO_POSITIONS; i++) {
        gpio_line(i, gpio.item[i].name, sizeof gpio.item[i].name);
        gpio.item[i].folder = false;
    }
    c = row(out, &n, CONTROL_LIST, GPIO_LIST, "The 40-pin header");
    if (c != NULL) {
        c->item = gpio.item, c->items = GPIO_POSITIONS, c->lines = GPIO_LIST_LINES, c->item_icon = ICON_MEMORY;
        c->marked = true, c->chosen = gpio.chosen;
    }
    gpio_button(out, &n, GPIO_HIGH, "Switch on (drive high)");
    gpio_button(out, &n, GPIO_LOW, "Switch off (drive low)");
    gpio_button(out, &n, GPIO_FREE, "Let go (an input again)");
    fact_add(out, &n, FACT_NO_SHARE, "Status", "%s",
             gpio.said[0] != '\0' ? gpio.said : "Choose a pin. What is switched here stays so while System Settings is open.");
    fact_add(out, &n, FACT_NO_SHARE, "Levels", "3.3 V logic: never put 5 V on a pin.");
    gpio_listen_rows(out, &n);
    return n;
}

/* The listener's rows acted on; false for a row that is not one of them. */
static bool gpio_listen_act(const struct control *c) {
    const char *fault;
    if (c->id == GPIO_LISTEN_KIND) {
        gpio.listen = c->chosen <= LISTEN_BUS ? (enum listen_kind)c->chosen : LISTEN_SERIAL;
    } else if (c->id == GPIO_LISTEN_SET && gpio.listen == LISTEN_SERIAL) {
        snprintf(gpio.serial_speed, sizeof gpio.serial_speed, "%.11s", c->value);
    } else if (c->id == GPIO_LISTEN_SET) {
        snprintf(gpio.clocked_pads, sizeof gpio.clocked_pads, "%.23s", c->value);
    } else if (c->id == GPIO_LISTEN_GO) {
        fault = gpio_listen_start();
        snprintf(gpio.said, sizeof gpio.said, "%s", fault != NULL ? fault : "Listening: what is heard shows below.");
    } else {
        return false;
    }
    return true;
}

static void gpio_act(const struct control *c) {
    const struct gpio_position *p;
    char why[FACT_VALUE];
    int rc;
    if (c->id == GPIO_LIST) {
        gpio.chosen = c->chosen;
        gpio.said[0] = '\0';
        return;
    }
    if (gpio_listen_act(c)) {
        return;
    }
    p = gpio_chosen();
    if (p == NULL || gpio.pads < 0) {
        return;
    }
    rc = c->id == GPIO_FREE ? gpio_release(gpio.pads, p->pad) : gpio_output(gpio.pads, p->pad, c->id == GPIO_HIGH);
    if (rc == 0) {
        snprintf(gpio.said, sizeof gpio.said, "GPIO%u (position %u) is %s.", p->pad, gpio.chosen + 1u,
                 c->id == GPIO_FREE ? "an input again" : (c->id == GPIO_HIGH ? "driven high" : "driven low"));
    } else {
        snprintf(why, sizeof why, "%s", rc == -EBUSY ? "another program is driving it" : strerror(-rc));
        snprintf(gpio.said, sizeof gpio.said, "GPIO%u was not changed: %.120s.", p->pad, why);
    }
}

static const struct pane all_panes[] = {
    {.name = "Desktop", .icon = ICON_PREFERENCES, .about = "How the desktop looks and tells the time.", .fill = desktop_fill, .act = desktop_act},
    {.name = "Display", .icon = ICON_MONITOR, .about = "The screen this computer shows on.", .fill = display_fill, .act = display_act},
    {.name = "Date & Time", .icon = ICON_CALENDAR, .about = "The time zone this computer keeps.", .fill = time_fill, .act = time_act},
    {.name = "Network", .icon = ICON_BROWSER, .about = "This computer's name, and how it is connected.", .fill = network_fill, .act = network_act},
    {.name = "Wi-Fi", .icon = ICON_BROWSER, .about = "The Wi-Fi card, the networks it hears, and the one this computer is on.", .fill = wifi_fill, .act = wifi_act},
    {.name = "Internet Sharing", .icon = ICON_BROWSER, .about = "This computer's Internet connection given to others plugged into it.", .fill = sharing_fill, .act = sharing_act},
    {.name = "Firewall", .icon = ICON_SYSTEM_FOLDER, .about = "What may come in from the network: the ports that are open.", .fill = firewall_fill, .act = firewall_act},
    {.name = "Bluetooth", .icon = ICON_APP, .about = "The Bluetooth dongle and the devices near it.", .fill = bluetooth_fill, .act = bluetooth_act},
    {.name = "Printers", .icon = ICON_APP, .about = "The printers this computer prints on.", .fill = printers_fill, .act = printers_act},
    {.name = "Hardware", .icon = ICON_MEMORY, .about = "Every device of this computer, by kind.", .fill = hardware_fill},
    {.name = "GPIO", .icon = ICON_MEMORY, .about = "The 40-pin header: a pin switched on, off, or read.", .fill = gpio_fill, .act = gpio_act},
    {.name = "Storage", .icon = ICON_DRIVE, .about = "The disks in use and how full they are.", .fill = storage_fill},
    {.name = "Memory", .icon = ICON_MEMORY, .about = "Where this computer's memory is right now.", .fill = memory_fill},
    {.name = "Sound", .icon = ICON_MEDIA, .about = "Where sound goes, and how it is shaped.", .fill = sound_fill, .act = sound_act, .say = sound_say},
    {.name = PANE_CONTROLLERS, .icon = ICON_APP, .about = "The game controllers plugged in, and what they are doing.", .fill = controllers_fill},
    {.name = "This RIO OS", .icon = ICON_HOME, .about = "What this system is.", .fill = about_fill},
    {.name = "Software Update", .icon = ICON_RESTART, .about = "The installed version and where new ones come from.", .fill = update_fill, .act = update_act},
};

const struct pane *pane_mixer(void) {
    static const struct pane mixer = {.name = "Volume", .icon = ICON_MEDIA, .about = "The global volume, and each app playing now.",
                                      .fill = mixer_fill, .act = sound_act};
    return &mixer;
}

const struct pane *panes(uint32_t *count) {
    *count = sizeof all_panes / sizeof all_panes[0];
    return all_panes;
}
