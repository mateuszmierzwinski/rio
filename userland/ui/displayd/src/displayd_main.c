/* displayd — RIO's display server (plan E4.3): the desktop on /dev/fb0, its
 * icons and Menu starting programs, programs' and Wayland clients' windows,
 * the pointer and keys from the input ring and /dev/hid. With -d also the
 * four painted demo windows the desktop was first measured with.
 *
 *   displayd [-f /dev/fb0] [-s seconds] [-r rate] [-d] */
#define _GNU_SOURCE /* POSIX_SPAWN_SETSID */
#include <errno.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <limits.h>
#include <signal.h>
#include <stdatomic.h>
#include <math.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <spawn.h>
#include <unistd.h>

#include "beam.h"
#include "cursor.h"
#include "client_areas.h"
#include "clients.h"
#include "demo.h"
#include "sysmeter.h"
#include "hid.h"
#include "input.h"
#include "launch.h"
#include "menu.h"
#include "padwatch.h"
#include "picture.h"
#include "wallpaper.h"
#include "icons.h"
#include "look.h"
#include "theme.h"
#include "wm.h"
#include "chrome.h"
#include "desktop.h"
#include "core/bootlogo.h"
#include "desktop_settings.h"
#include "back_area.h"
#include "gpu.h"
#include "scene.h"
#include "shotkeys.h"
#include "screen.h"
#include "rio-transport.h"
#include "wl_server.h"
#include "mixer.h"
#include "rects.h"
#include "volsheet.h"

struct options {
    const char *fb, *font, *keymap;
    double seconds;
    int rate;
    bool no_planes; /* -P: the cursor on the overlay, nothing lifted: to compare against */
    /* -L: a dragged window rides the overlay plane (E4.7). Off by default: the
     * plane is opaque, so it carried the window's whole rectangle along, the
     * wallpaper beside its tab and whatever overlapped it included (Matt,
     * 2026-12-23). A dragged window is composed like any other until the
     * plane blends by its pixels' alpha. */
    bool lift;
    bool demo; /* -d: the four painted demo windows */
    bool gpu;  /* -g: the desktop composed by the accelerant (E2.16), on a processor when it cannot be */
};

struct stats {
    uint64_t frames, rects, slow, drag_frames, lifted_frames;
    double busy_total, busy_max, demo, cursor, drag_busy, lifted_busy;
    double worst[5]; /* the longest each part of a frame took: see `part_names` */
    uint64_t keys;   /* key presses whose window drew again: see `key_shown` */
    double key_total, key_worst;
};

enum frame_part { PART_INPUT, PART_PROGRAMS, PART_EACH_SECOND, PART_PANEL, PART_COMPOSING };
static const char *const part_names[5] = {"input and the cursor", "programs' requests", "the once-a-second look", "the panel",
                                          "composing and showing"};

/* Everything the server runs with, off the stack. */
#define ICON_MENU_ROWS 8u /* rows of a right-click menu of the desktop, at most */
#define DESKTOP_PLACES_PATH "/root/.config/rio/desktop-icons"
#define DRAG_SLACK 6 /* pixels the pointer moves with the button down before an icon follows it */

static struct {
    struct screen screen;
    struct canvas back, wallpaper, blurred, panel;
    struct canvas panel_glass;    /* the panel's glass alone, for the GPU: its content is said (panel_said) */
    struct canvas_list panel_said;
    bool font_known;              /* the font is one of the system's: what is drawn with it can be said */
    struct scene scene;
    struct demo demo;
    struct panel_state panel_state;
    struct sysmeter meters;
    uint64_t looks_taken; /* of the looking thread's: `a_new_look` */
    uint32_t key_waits_for; /* the window a timed key press went to; 0: none is timed */
    uint64_t key_damages;   /* that window's damage count when it was pressed */
    double key_at;          /* when it was read */
    struct stats stats;
    struct canvas_font font;
    uint8_t *font_bytes; /* the font's file, kept: the font reads it as it draws */
    struct input input;
    bool has_input;      /* the input ring or /dev/hid is there: the cursor is the pointer's */
    int hid_fd;          /* /dev/hid: a USB keyboard and mouse (E4.5); -1: none */
    struct hid_pointer hid;
    struct padwatch pads;
    struct wm wm;
    uint32_t pointer_shape; /* the window_pointer the cursor shows */
    struct client_areas areas;
    struct clients clients; /* programs' windows; control NULL: none */
    uint32_t lifted;        /* the window on the overlay plane while dragged; 0: none */
    bool lifting;           /* -L: dragged windows are lifted at all */
    bool has_demo;          /* -d: the painted demo windows are open */
    uint32_t menu;          /* the open Menu's window; 0: closed */
    uint32_t submenu;       /* the window of its open submenu; 0: none */
    int status_said;        /* what /run/displayd.status says: 0 nothing yet, 1 a processor composes, 2 the GPU */
    struct menu menu_state; /* what is typed, picked out and open in it (menu.h) */
    int32_t menu_x, menu_y; /* where the pointer was when the Menu last followed it: a pointer at rest leaves the keys' choice alone */
    int32_t icon;           /* the desktop icon pressed last; -1: none */
    uint32_t icon_menu;     /* the desktop's right-click menu, when open (the scene's id); 0: not */
    struct launch_entry icon_menu_row[ICON_MENU_ROWS];
    uint32_t icon_menu_rows;
    int32_t icon_menu_lit;
    uint32_t full;          /* the window that has the whole screen, or 0 */
    bool full_panel_was_under; /* where the panel was before it took the screen */
    uint32_t btsheet;       /* the Bluetooth sheet's window, when it is open */
    enum btsheet_part bt_lit; /* the part of it under the pointer */
    uint32_t wifisheet;           /* the sheet the panel's Wi-Fi icon opens; 0: closed */
    enum wifisheet_part wifi_lit; /* the part of it under the pointer */
    uint32_t wifi_lit_index;
    uint32_t bt_lit_index;
    uint32_t volume;        /* the volume sheet's window, when it is open */
    bool volume_held, volume_link_lit; /* its slider is being dragged; its link is under the pointer */
    struct streams_area *sound; /* the sound server's volumes, attached when the sheet first opens */
    uint32_t icon_sub;      /* its second list, when one is open */
    const struct launch_entry *icon_sub_row;
    uint32_t icon_sub_rows;
    int32_t icon_sub_lit, icon_sub_of; /* the row picked out in it; the first list's row it belongs to */
    int32_t grabbed;        /* the desktop icon the left button went down on; -1: none */
    int32_t grab_x, grab_y; /* where */
    uint32_t ghost;         /* the picture that follows the pointer while it is dragged; 0: not dragged yet */
    bool places_owed;       /* the icons' places changed and are not handed to the looking thread yet */
    uint32_t pulled;        /* the kernel's count of disks pulled out in use, as last seen */
    bool pulled_known;
    bool alt;               /* an Alt key is held */
    bool super, super_used; /* a Windows key is held; another key was pressed with it */
    bool shift;             /* a Shift key is held */
    bool leaving;           /* the farewell is on the screen (farewell) */
    uint32_t leaving_step;  /* the farewell bar's step last drawn */
    uint32_t tip;           /* a status icon's tip, open; 0: none */
    uint32_t notice;        /* a notice, open; 0: none */
    double notice_until;    /* when it is taken down */
    double verdict_at;      /* when to read what became of a hibernation asked for; 0: none asked */
    enum panel_status tip_over; /* the status icon the pointer is on */
    double tip_since;       /* since when */
    uint32_t windows_seen;  /* how many windows the taskbar was last drawn for */
    uint32_t top_seen;      /* the topmost window when windows_changed last looked */
    uint32_t keys_top;      /* the topmost window when keys_follow_the_top last looked */
    double icon_at;         /* when: a second press within DOUBLE_CLICK_S starts it */
    char wallpaper_path[DESKTOP_WALLPAPER_PATH]; /* the wallpaper shown: a picture's path, "" the desktop's own, THEMED a live theme's */
    time_t zone_changed; /* /etc/localtime's time when last read; 0: none */
    uint32_t look;       /* the look word in force (look.h); 0: plain day */
    enum theme theme;    /* the live theme followed; THEME_NONE: none */
    uint32_t theme_step; /* which THEME_STEP_MINUTES of the day its picture was last made for */
    int32_t veil;        /* how frosted windows are, as set */
    time_t settings_changed; /* the settings file's time when it was last read */
    off_t settings_size;
    struct wls wayland;     /* Wayland clients' windows (plan E4.8) */
    bool has_wayland;
    struct gpu gpu;         /* the accelerant composing the scene (-g, plan E2.16) */
    bool gpu_on;
    struct back_area back_area; /* the back buffer's named area, when it has one (-g) */
} d;

#define DEFAULT_FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define DEFAULT_KEYMAP "/usr/share/rio/xkb/us.xkb"
#define FONT_BYTES_MAX (4u << 20)

/* The system's font, read whole (stb_truetype reads it as it draws): true when
 * it is there and a font. Without one the desktop draws no text. */
/* The file's bytes, read whole into d.font_bytes: its length, or 0. */
static size_t read_font_file(FILE *f) {
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (n <= 0 || (unsigned long)n > FONT_BYTES_MAX || fseek(f, 0, SEEK_SET) != 0) {
        return 0;
    }
    d.font_bytes = malloc((size_t)n);
    if (d.font_bytes == NULL || fread(d.font_bytes, 1, (size_t)n, f) != (size_t)n) {
        return 0;
    }
    return (size_t)n;
}

static bool load_font(const char *path) {
    FILE *f = fopen(path, "rb");
    size_t n = f != NULL ? read_font_file(f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return n != 0 && canvas_font_load(&d.font, d.font_bytes, n) == 0;
}

#define KEY_ALT_L 0xffe9u /* X keysyms, as the input ring carries them */
#define KEY_ALT_R 0xffeau
#define KEY_F4 0xffc1u
#define KEY_TAB 0xff09u
#define KEY_UP 0xff52u
#define KEY_DOWN 0xff54u
#define KEY_PAGE_UP 0xff55u
#define KEY_PAGE_DOWN 0xff56u
#define ZOOM_TOP_EDGE 2     /* a window let go with the pointer this near the top is maximized */
#define ZOOM_PULL_AWAY 48   /* a maximized one dragged this far down is put back */
#define ZOOM_BACK_Y 48      /* where a window maximized by the hand comes back to */
#define ZOOM_GRAB_X 90      /* where on its tab the pointer holds it then */
#define KEY_SUPER_L 0xffebu /* the Windows keys */
#define KEY_SUPER_R 0xffecu
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u

extern char **environ;

static void update_panel(void);
static void take_settings(void);
static void close_menu(void);
static void start_looking(void);
static void use_the_programs_own_icons(void);
static void icons_changed(void);

/* ── input: the pointer and keys from the ring ─────────────────────────────── */

/* Whether a press at screen (x, y) can be the panel's: it is above the
 * windows, or no window covers it there. */
static bool panel_reachable(int32_t x, int32_t y) {
    return !d.scene.panel_under || wm_window_at(&d.scene, x, y) == 0;
}

static uint32_t panel_button(void *ctx, int32_t x, int32_t y) {
    uint32_t id = panel_reachable(x, y) ? desktop_panel_window_at(d.scene.panel_at, &d.panel_state, x, y) : 0;
    (void)ctx;
    if (id != 0) {
        scene_hide(&d.scene, id, false); /* a minimized one comes back with the press on its plate */
    }
    return id;
}

/* Window `id` asked to close, whoever owns it: its program or its Wayland
 * client decides. False for 0 and for a window that is neither's. */
static bool ask_close(uint32_t id) {
    return id != 0 && (clients_ask_close(&d.clients, id) || (d.has_wayland && wls_ask_close(&d.wayland, id)));
}

/* Alt+Tab: the window at the bottom of the pile comes to the top (a
 * minimized one shown again), so that pressing it again and again goes round
 * them all. The open Menu is no window to go to: it is closed first. Keys
 * follow (keys_follow_the_top). */
static void next_window(void) {
    close_menu();
    if (d.scene.windows > 1) {
        uint32_t id = d.scene.window[d.scene.order[0]].id;
        scene_hide(&d.scene, id, false);
        scene_raise(&d.scene, id);
        update_panel();
    }
}

/* Window `id` made to fill the screen, or put back: a program's that it
 * resizes, or a Wayland toplevel. Others stay as they are. */
static void zoom(uint32_t id, bool on) {
    if (id != 0 && !clients_zoom(&d.clients, id, on, scene_zoom_area(&d.scene)) && d.has_wayland) {
        (void)wls_zoom(&d.wayland, id, on);
    }
}

/* A program's window takes the whole screen, or gives it back
 * (REQ_FULLSCREEN): as large as the screen and its tab's rows more, placed
 * so the tab is above the screen's top, with the panel under the windows
 * while it lasts and where it was before afterwards. One window at a time;
 * a window that cannot be resized is left as it is. */
static void fullscreen(uint32_t id, bool on) {
    struct canvas_rect screen = scene_zoom_area(&d.scene);
    /* a window's own picture begins with the rows its tab stands on: those go above the screen's top, so what the program draws below them is the whole screen */
    struct canvas_rect whole = {screen.x, screen.y - CHROME_TITLE_HEIGHT, screen.w, screen.h + CHROME_TITLE_HEIGHT};
    if (on && d.full == 0 && clients_zoom(&d.clients, id, true, whole)) {
        d.full = id, d.full_panel_was_under = d.scene.panel_under;
        scene_set_panel_under(&d.scene, true);
    } else if (!on && d.full == id && id != 0) {
        (void)clients_zoom(&d.clients, id, false, whole);
        scene_set_panel_under(&d.scene, d.full_panel_was_under);
        d.full = 0;
    }
}

/* A window that had the whole screen and is gone (its program ended
 * without giving the screen back): the panel returns to where it was. */
static void fullscreen_outlived(void) {
    struct canvas_rect at;
    if (d.full != 0 && scene_place(&d.scene, d.full, &at) != 0) {
        scene_set_panel_under(&d.scene, d.full_panel_was_under);
        d.full = 0;
    }
}

static bool zoomed(uint32_t id) {
    return clients_zoomed(&d.clients, id) || (d.has_wayland && wls_zoomed(&d.wayland, id));
}

/* Window `id` out of sight and under the others: its taskbar plate, or
 * Alt+Tab, brings it back. */
static void minimize(uint32_t id) {
    if (id != 0) {
        scene_hide(&d.scene, id, true);
        scene_lower(&d.scene, id);
        update_panel();
    }
}

/* A Windows key went down or up. Alone (pressed and let go with no other
 * key between) it puts the panel over the windows, or back under them; held,
 * it makes the next keys the desktop's (super_chord). */
static bool super_key(bool down) {
    if (!down && d.super && !d.super_used) {
        scene_set_panel_under(&d.scene, !d.scene.panel_under);
    }
    d.super = down, d.super_used = false;
    return true;
}

/* A key with a Windows key held, as KDE has them: Up or Page Up maximizes
 * the focused window; Down or Page Down puts a maximized one back, and
 * minimizes one that is not. Every key with it is the desktop's. */
static bool super_chord(uint32_t keysym, bool down) {
    d.super_used = true;
    if (!down) {
        return true;
    }
    switch (keysym) {
    case KEY_UP:
    case KEY_PAGE_UP:
        zoom(d.wm.focus, true);
        break;
    case KEY_DOWN:
    case KEY_PAGE_DOWN:
        if (zoomed(d.wm.focus)) {
            zoom(d.wm.focus, false);
        } else {
            minimize(d.wm.focus);
        }
        break;
    default:
        break;
    }
    return true;
}

static void start(const struct launch_entry *e);

/* A key that is the screenshot tool's (shotkeys.h): the tool is started as
 * the key asks, on the press; the release is spent too. */
static bool shot_key(uint32_t keysym, bool down) {
    enum shot_action action = shotkeys_action(keysym, d.super, d.shift);
    if (action == SHOT_NOTHING) {
        return false;
    }
    d.super_used = d.super_used || d.super;
    if (down) {
        start(shotkeys_entry(action));
    }
    return true;
}

/* A key with Alt held: Tab goes to the next window, F4 asks the focused one
 * to close. True when it was one of those. */
static bool alt_chord(uint32_t keysym, bool down) {
    if (keysym != KEY_TAB && keysym != KEY_F4) {
        return false;
    }
    if (down && keysym == KEY_TAB) {
        next_window();
    } else if (down) {
        (void)ask_close(d.wm.focus);
    }
    return true;
}

/* Whether this key is the desktop's own, not the focused program's: a
 * Windows key and what is pressed with it, Alt+Tab, Alt+F4. Programs see Alt
 * itself too; so are the screenshot tool's keys (shotkeys.h). True when the
 * key is spent. */
static bool desktop_key(uint32_t keysym, bool down) {
    if (shot_key(keysym, down)) {
        return true;
    }
    switch (keysym) {
    case KEY_SHIFT_L:
    case KEY_SHIFT_R:
        d.shift = down;
        return false;
    case KEY_ALT_L:
    case KEY_ALT_R:
        d.alt = down;
        return false;
    case KEY_SUPER_L:
    case KEY_SUPER_R:
        return super_key(down);
    default:
        break;
    }
    if (d.super) {
        return super_chord(keysym, down);
    }
    return d.alt && alt_chord(keysym, down);
}

/* A press on a program window's close button is the program's (it decides
 * whether to close); anything else goes to the window manager first (raise,
 * focus, drag), then to the program whose window is under the pointer,
 * unless a drag has it. */
/* A fresh press on a program's or a Wayland client's close button: theirs to
 * act on (they decide whether to close), and nothing else's. */
static bool close_pressed(uint32_t under, int32_t x, int32_t y, uint32_t buttons) {
    bool fresh = (buttons & 1u) != 0 && (d.wm.buttons & 1u) == 0;
    if (fresh && panel_reachable(x, y) && ask_close(desktop_panel_close_at(d.scene.panel_at, &d.panel_state, x, y))) {
        return true;
    }
    if (fresh && clients_on_close(&d.clients, under, x, y)) {
        clients_pointer(&d.clients, under, x, y, buttons);
        return true;
    }
    if (fresh && clients_on_zoom(&d.clients, under, x, y)) {
        zoom(under, !zoomed(under));
        return true;
    }
    if (fresh && clients_tab_pressed(&d.clients, under, x, y)) {
        return true;
    }
    return fresh && d.has_wayland && (wls_close_pressed(&d.wayland, under, x, y) || wls_zoom_pressed(&d.wayland, under, x, y));
}

/* ── the launcher: the Menu and the desktop's icons (launch.h) ─────────────── */

#define DOUBLE_CLICK_S 0.5
#define HIBERNATE_VERDICT_S 1.5 /* how long after the tool is started its result is read */
#define NOTICE_S 6.0            /* how long a notice stays */
#define RUNTIME_DIR "/tmp/xdg" /* XDG_RUNTIME_DIR of what is started: Wayland clients need one */

static double now(void);

#define FILES_TO_MARK 256 /* displayd's descriptors are few; this bounds the walk */

/* Every descriptor displayd holds but the standard three is marked to close
 * in a program it starts: the screen, the input, the areas, its clients'
 * sockets are displayd's alone. A program that inherited /dev/fb0 kept the
 * screen held after the desktop stopped, and the kernel then refused to
 * change the display's mode (2026-12-24). Done at each start, since clients'
 * descriptors come and go. */
static void keep_our_files_to_ourselves(void) {
    for (int fd = 3; fd < FILES_TO_MARK; fd++) {
        int flags = fcntl(fd, F_GETFD);
        if (flags >= 0 && (flags & FD_CLOEXEC) == 0) {
            (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
        }
    }
}

/* The program started and forgotten: its own session, displayd's environment
 * (which has a runtime directory). SIGCHLD is ignored here, so nothing is
 * left to reap; the program gets it back as it is by default, or it could
 * not wait for a child of its own (System Settings could not tell whether
 * its network tool had worked, 2026-12-24). Spawned, not forked: a fork
 * copies every page displayd has mapped, and the desktop stood still for a
 * second at each start (Matt, 2026-12-23). */
static void start(const struct launch_entry *e) {
    posix_spawnattr_t attr;
    sigset_t defaults;
    pid_t pid;
    int failed;
    if (e->argv[0] == NULL || posix_spawnattr_init(&attr) != 0) {
        return;
    }
    (void)sigemptyset(&defaults);
    (void)sigaddset(&defaults, SIGCHLD);
    (void)posix_spawnattr_setsigdefault(&attr, &defaults);
    (void)posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF);
    keep_our_files_to_ourselves();
    failed = posix_spawn(&pid, e->argv[0], NULL, &attr, (char *const *)e->argv, environ);
    fprintf(stderr, "displayd: %s: %s\n", e->argv[0], failed != 0 ? strerror(failed) : "started");
    (void)posix_spawnattr_destroy(&attr);
    d.verdict_at = e->hibernates ? now() + HIBERNATE_VERDICT_S : d.verdict_at;
}

/* ── a notice: one line the desktop has to say, shown for a while ─────────── */

static void close_notice(void) {
    if (d.notice != 0) {
        scene_close(&d.scene, d.notice);
        d.notice = 0;
    }
}

/* `text` in a small window at the top of the screen, centred, for NOTICE_S. */
static void show_notice(const char *text) {
    int32_t w = desktop_tip_text_width(d.panel_state.font, text) + 18;
    struct canvas_rect at = {(d.back.width - w) / 2, 40, w, 28};
    close_notice();
    d.notice = scene_open(&d.scene, at);
    if (d.notice != 0) {
        desktop_tip_draw(scene_surface(&d.scene, d.notice), d.panel_state.font, text);
        scene_window_changed(&d.scene, d.notice, (struct canvas_rect){0, 0, at.w, at.h});
        d.notice_until = now() + NOTICE_S;
    }
}

/* A moment after Hibernate was chosen: if the machine would not (it does
 * not while USB is in use), say why; a machine that did is not here to ask.
 * And a notice whose time is over is taken down. */
static void notices(void) {
    static char text[1024];
    char words[LAUNCH_NOTICE];
    if (d.verdict_at != 0.0 && now() >= d.verdict_at) {
        FILE *f = fopen("/proc/hibernate", "r");
        size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
        if (f != NULL) {
            fclose(f);
        }
        text[n] = '\0';
        d.verdict_at = 0.0;
        if (launch_refusal(text, words)) {
            show_notice(words);
        }
    }
    if (d.notice != 0 && now() >= d.notice_until) {
        close_notice();
    }
}

/* The desktop as a folder, at start: the folder made if it is not there, the
 * grid sized for the screen left of the panel, and the icons' kept places
 * read (before the looking thread runs: nothing else reads files here). */
static void take_the_desktop_folder(int32_t width, int32_t height) {
    static char text[8192];
    FILE *f = fopen(DESKTOP_PLACES_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    (void)mkdir("/root/.config", 0700);
    (void)mkdir("/root/.config/rio", 0700);
    (void)mkdir(LAUNCH_DESKTOP_DIR, 0755);
    (void)mkdir(LAUNCH_MENU_DIR, 0755);
    launch_screen(desktop_panel_at(width, height).x, height);
    launch_places_take(text);
}

static void close_submenu(void) {
    if (d.submenu != 0) {
        scene_close(&d.scene, d.submenu);
        d.submenu = 0;
    }
}

static void close_menu(void) {
    close_submenu();
    if (d.menu != 0) {
        scene_close(&d.scene, d.menu);
        d.menu = 0;
    }
}

/* Sheet `*id` at `at` with its picture: opened, or opened anew when it is to
 * stand elsewhere or be another size (what was typed changed its rows). */
static void show_sheet(uint32_t *id, struct canvas_rect at, void (*draw)(struct canvas *, const struct canvas_font *,
                                                                         const struct menu *)) {
    struct canvas_rect now_at;
    if (*id != 0 && (scene_place(&d.scene, *id, &now_at) != 0 || memcmp(&now_at, &at, sizeof at) != 0)) {
        scene_close(&d.scene, *id);
        *id = 0;
    }
    *id = *id != 0 ? *id : scene_open(&d.scene, at);
    if (*id != 0) {
        draw(scene_surface(&d.scene, *id), d.panel_state.font, &d.menu_state);
        scene_window_changed(&d.scene, *id, (struct canvas_rect){0, 0, at.w, at.h});
    }
}

/* The Menu's sheet and its open submenu's as the Menu stands. */
static void show_menu(void) {
    struct canvas_rect at = menu_place(&d.menu_state, desktop_menu_tab_at(), d.back.height);
    struct canvas_rect sub = menu_sub_place(&d.menu_state, at, d.back.height);
    uint32_t was = d.menu;
    show_sheet(&d.menu, at, menu_draw);
    if (sub.w == 0 || d.menu != was) {
        close_submenu(); /* none is open, or the sheet under it was opened anew and lies over it */
    }
    if (sub.w != 0 && d.menu != 0) {
        show_sheet(&d.submenu, sub, menu_sub_draw);
    }
}

static void open_menu(void) {
    menu_reset(&d.menu_state);
    d.menu_x = d.wm.x, d.menu_y = d.wm.y;
    show_menu();
}

/* The pointer is at screen (x, y) with the menu open: what is under it is
 * picked out and a submenu's row opens it, drawn again only when that
 * changes. A pointer that has not moved changes nothing: what the keys
 * picked out stays. */
static void menu_pointed_at(int32_t x, int32_t y) {
    uint32_t over = d.menu != 0 ? wm_window_at(&d.scene, x, y) : 0;
    struct canvas_rect at;
    bool changed;
    if (d.menu == 0 || (x == d.menu_x && y == d.menu_y)) {
        return;
    }
    d.menu_x = x, d.menu_y = y;
    if (over != 0 && over == d.submenu && scene_place(&d.scene, over, &at) == 0) {
        changed = menu_point_sub(&d.menu_state, x - at.x, y - at.y);
    } else if (over == d.menu && scene_place(&d.scene, over, &at) == 0) {
        changed = menu_point(&d.menu_state, x - at.x, y - at.y);
    } else {
        changed = menu_point_away(&d.menu_state);
    }
    if (changed) {
        show_menu();
    }
}

/* A press with the menu open: on a program, it is started and the menu
 * closes; elsewhere on its sheets (the search field, a submenu's row) it
 * stays; anywhere else it closes. True when the press was on a sheet (and
 * so is spent). */
static bool menu_press(int32_t x, int32_t y) {
    uint32_t over = wm_window_at(&d.scene, x, y);
    bool on_sub = over != 0 && over == d.submenu, inside = on_sub || over == d.menu;
    const struct launch_entry *e;
    d.menu_x = -1; /* the press is where the pointer is, whatever the keys chose since */
    menu_pointed_at(x, y);
    e = inside ? menu_pressed(&d.menu_state, on_sub) : NULL;
    if (e != NULL || !inside) {
        close_menu();
    }
    if (e != NULL) {
        start(e);
    }
    return inside;
}

/* A key that went down while the Menu is open: it types into the search
 * field, moves among the rows, starts what is picked out or closes the
 * Menu. True when the key was the Menu's. */
static bool menu_takes_key(uint32_t keysym) {
    const struct launch_entry *e;
    switch (menu_key(&d.menu_state, keysym)) {
    case MENU_KEY_NOT_OURS:
        return false;
    case MENU_KEY_CHANGED:
        show_menu();
        break;
    case MENU_KEY_START:
        e = menu_chosen(&d.menu_state);
        close_menu();
        start(e);
        break;
    case MENU_KEY_CLOSE:
        close_menu();
        break;
    default:
        break;
    }
    return true;
}

/* ── the desktop's right-click menus ───────────────────────────────────── */

static void close_icon_sub(void) {
    if (d.icon_sub != 0) {
        scene_close(&d.scene, d.icon_sub);
        d.icon_sub = 0;
    }
    d.icon_sub_of = -1;
}

static void close_icon_menu(void) {
    close_icon_sub();
    if (d.icon_menu != 0) {
        scene_close(&d.scene, d.icon_menu);
        d.icon_menu = 0;
    }
}

/* Sheet `id`, a list of rows with one picked out, drawn. */
static void draw_rows(uint32_t id, const struct launch_entry *row, uint32_t rows, int32_t lit) {
    struct canvas_rect at;
    if (id != 0 && scene_place(&d.scene, id, &at) == 0) {
        menu_icon_draw(scene_surface(&d.scene, id), d.panel_state.font, row, rows, lit);
        scene_window_changed(&d.scene, id, (struct canvas_rect){0, 0, at.w, at.h});
    }
}

static void draw_icon_menu(void) {
    draw_rows(d.icon_menu, d.icon_menu_row, d.icon_menu_rows, d.icon_sub_of >= 0 ? d.icon_sub_of : d.icon_menu_lit);
    draw_rows(d.icon_sub, d.icon_sub_row, d.icon_sub_rows, d.icon_sub_lit);
}

/* A right press at (x, y) on the desktop: an icon's menu, or on bare
 * wallpaper the desktop's own. True when one opened. */
static bool open_icon_menu(int32_t x, int32_t y) {
    bool bare = wm_window_at(&d.scene, x, y) == 0;
    int32_t i = bare ? launch_icon_at(d.back.height, x, y) : -1;
    uint32_t count = 0;
    const struct launch_entry *own = launch_desktop_menu(&count);
    close_icon_menu();
    if (!bare) {
        return false;
    }
    if (i >= 0) {
        d.icon_menu_rows = launch_icon_menu((uint32_t)i, d.icon_menu_row);
    } else {
        d.icon_menu_rows = count < ICON_MENU_ROWS ? count : ICON_MENU_ROWS;
        memcpy(d.icon_menu_row, own, d.icon_menu_rows * sizeof own[0]);
    }
    if (d.icon_menu_rows == 0) {
        return false;
    }
    d.icon_menu_lit = -1;
    d.icon_menu = scene_open(&d.scene, menu_icon_place(d.icon_menu_rows, x, y, d.back.width, d.back.height));
    draw_icon_menu();
    return d.icon_menu != 0;
}

/* The row of sheet `id` (of `rows` rows) under screen (x, y), or -1. */
static int32_t row_under(uint32_t id, uint32_t rows, int32_t x, int32_t y) {
    struct canvas_rect at;
    if (id == 0 || wm_window_at(&d.scene, x, y) != id || scene_place(&d.scene, id, &at) != 0) {
        return -1;
    }
    return menu_icon_row_at(rows, x - at.x, y - at.y);
}

/* The second list of the first's row `row` opened beside it (to its left
 * when the screen ends), or shut when that row has none. */
static void follow_with_the_sub(int32_t row) {
    struct canvas_rect at;
    uint32_t count = 0;
    const struct launch_entry *sub = row >= 0 ? launch_submenu(d.icon_menu_row[row].argv[0], &count) : NULL;
    if (row == d.icon_sub_of || (row < 0 && d.icon_sub != 0)) {
        return; /* the same one; or the pointer is on its way across to it */
    }
    close_icon_sub();
    if (sub == NULL || scene_place(&d.scene, d.icon_menu, &at) != 0) {
        return;
    }
    d.icon_sub_row = sub, d.icon_sub_rows = count, d.icon_sub_lit = -1, d.icon_sub_of = row;
    at.x = at.x + at.w + MENU_ICON_WIDTH > d.back.width ? at.x - MENU_ICON_WIDTH : at.x + at.w;
    d.icon_sub = scene_open(&d.scene, menu_icon_place(count, at.x, at.y + row * (at.h / (int32_t)d.icon_menu_rows), d.back.width,
                                                      d.back.height));
}

/* The icons' places changed: kept, and everything drawn again. */
static void places_changed(void) {
    d.places_owed = true;
    icons_changed();
}

/* A row chosen: displayd's own ("desk:..."), or a program to start. A row
 * that only opens a list ("sub:...") does nothing. */
static void do_row(const struct launch_entry *e) {
    const char *what = e->argv[0];
    if (what == NULL || strncmp(what, "sub:", 4) == 0) {
        return;
    }
    if (strcmp(what, "desk:align") == 0) {
        launch_icons_pack(LAUNCH_SORT_NONE);
    } else if (strcmp(what, "desk:sort-name") == 0) {
        launch_icons_pack(LAUNCH_SORT_NAME);
    } else if (strcmp(what, "desk:sort-type") == 0) {
        launch_icons_pack(LAUNCH_SORT_TYPE);
    } else if (strcmp(what, "desk:sort-date") == 0) {
        launch_icons_pack(LAUNCH_SORT_DATE);
    } else {
        start(e);
        return;
    }
    places_changed();
}

/* A fresh press with the menu open: the row under it is done and the menu
 * shuts; on a row that opens a list it stays; anywhere else it shuts, and a
 * right press there opens the menu of what is there. */
static void press_icon_menu(int32_t x, int32_t y, bool right) {
    int32_t sub = row_under(d.icon_sub, d.icon_sub_rows, x, y), row = row_under(d.icon_menu, d.icon_menu_rows, x, y);
    struct launch_entry chosen = {0};
    if (sub >= 0) {
        chosen = d.icon_sub_row[sub];
    } else if (row >= 0 && launch_submenu(d.icon_menu_row[row].argv[0], &(uint32_t){0}) != NULL) {
        return;
    } else if (row >= 0) {
        chosen = d.icon_menu_row[row];
    }
    close_icon_menu();
    if (sub >= 0 || row >= 0) {
        do_row(&chosen);
    } else if (right) {
        (void)open_icon_menu(x, y);
    }
}

/* The pointer for the desktop's menus: a fresh right press on the desktop
 * opens one; with one open, the row under the pointer is picked out, its
 * second list follows, and a fresh press is the menu's. True when the event
 * was the menu's (and so is spent). */
static bool icon_menu_pointer(int32_t x, int32_t y, uint32_t buttons) {
    bool left = (buttons & 1u) != 0 && (d.wm.buttons & 1u) == 0;
    bool right = (buttons & 4u) != 0 && (d.wm.buttons & 4u) == 0; /* bit 2: the right button */
    int32_t row, sub;
    if (d.icon_menu == 0) {
        return right && d.menu == 0 && open_icon_menu(x, y);
    }
    if (left || right) {
        press_icon_menu(x, y, right);
        return true;
    }
    row = row_under(d.icon_menu, d.icon_menu_rows, x, y), sub = row_under(d.icon_sub, d.icon_sub_rows, x, y);
    if (row != d.icon_menu_lit || sub != d.icon_sub_lit) {
        d.icon_menu_lit = row, d.icon_sub_lit = sub;
        follow_with_the_sub(row);
        draw_icon_menu();
    }
    return false;
}

/* ── an icon dragged to another place ──────────────────────────────────── */

static void drop_the_ghost(void) {
    if (d.ghost != 0) {
        scene_close(&d.scene, d.ghost);
        d.ghost = 0;
    }
}

/* The grabbed icon's picture on a small sheet of its own, under the pointer. */
static void follow_with_the_ghost(int32_t x, int32_t y) {
    uint32_t n = 0;
    const struct launch_entry *e = launch_desktop(&n);
    struct canvas_rect box = launch_icon_box(d.back.height, (uint32_t)d.grabbed);
    int32_t size = d.back.height * 64 / 1080;
    if (d.ghost == 0) {
        struct canvas *c;
        d.ghost = scene_open(&d.scene, (struct canvas_rect){x - box.w / 2, y - size / 2, box.w, size + 8});
        c = d.ghost != 0 ? scene_surface(&d.scene, d.ghost) : NULL;
        if (c != NULL) {
            canvas_fill(c, (struct canvas_rect){0, 0, c->width, c->height}, look_glass(160));
            icon_draw(c, e[d.grabbed].icon, (box.w - size) / 2, 4, size);
            scene_window_changed(&d.scene, d.ghost, (struct canvas_rect){0, 0, c->width, c->height});
        }
    }
    if (d.ghost != 0) {
        scene_move(&d.scene, d.ghost, x - box.w / 2, y - size / 2);
    }
}

/* The pointer while an icon is grabbed: past a little slack it is dragged
 * (its picture follows); let go, it takes the cell under the pointer. True
 * while it is being dragged: the event is spent. */
static bool icon_drag_pointer(int32_t x, int32_t y, uint32_t buttons) {
    bool dragged = d.ghost != 0;
    int32_t far = abs(x - d.grab_x) + abs(y - d.grab_y);
    if (d.grabbed < 0) {
        return false;
    }
    if ((buttons & 1u) != 0) {
        if (dragged || far > DRAG_SLACK) {
            follow_with_the_ghost(x, y);
        }
        return d.ghost != 0;
    }
    drop_the_ghost();
    if (dragged && launch_icon_drop((uint32_t)d.grabbed, x, y)) {
        places_changed();
    }
    d.grabbed = -1;
    return dragged;
}

/* Escape with the icon menu open closes it. True when the key was its. */
static bool icon_menu_takes_key(uint32_t keysym) {
    if (d.icon_menu == 0 || keysym != 0xff1bu) { /* Escape */
        return false;
    }
    close_icon_menu();
    return true;
}

/* A press on the bare desktop: on an icon twice within DOUBLE_CLICK_S, its
 * program is started. True when it was on an icon. */
static bool icon_press(int32_t x, int32_t y) {
    uint32_t n = 0;
    const struct launch_entry *e = launch_desktop(&n);
    bool bare = wm_window_at(&d.scene, x, y) == 0;
    int32_t i = bare ? launch_icon_at(d.back.height, x, y) : -1, was = d.icon;
    if (i >= 0 && i == d.icon && now() - d.icon_at < DOUBLE_CLICK_S) {
        start(&e[i]);
        d.icon_at = 0; /* a third press is a first again; it stays picked out */
        return true;
    }
    d.icon = bare ? i : d.icon, d.icon_at = now(); /* bare wallpaper: nothing is picked out */
    d.grabbed = i, d.grab_x = x, d.grab_y = y;
    if (d.icon != was) {
        icons_changed();
    }
    return i >= 0;
}

/* The status icon at a place on the screen: the Bluetooth one only when it is drawn. */
static enum panel_status status_icon_at(int32_t x, int32_t y) {
    enum panel_status which = desktop_panel_status_at(d.scene.panel_at, x, y);
    if (which == PANEL_STATUS_WIFI && !d.panel_state.wifi_there) {
        return PANEL_STATUS_NONE;
    }
    return which == PANEL_STATUS_BLUETOOTH && !d.panel_state.bt_there ? PANEL_STATUS_NONE : which;
}

/* ── the Bluetooth sheet (Matt, 2026-12-30, plan P1.8) ─────────────────── */

#define BT_COMMANDS BTSTATUS_COMMANDS

static void close_bluetooth(void) {
    if (d.btsheet != 0) {
        scene_close(&d.scene, d.btsheet);
        d.btsheet = 0;
    }
    d.bt_lit = BTSHEET_NOTHING;
}

static void draw_bluetooth(void) {
    int32_t h = btsheet_height(&d.panel_state.bt);
    btsheet_draw(scene_surface(&d.scene, d.btsheet), d.panel_state.font, &d.panel_state.bt, d.bt_lit, d.bt_lit_index);
    scene_window_changed(&d.scene, d.btsheet, (struct canvas_rect){0, 0, BTSHEET_WIDTH, h});
}

static void open_bluetooth(void) {
    int32_t h = btsheet_height(&d.panel_state.bt);
    d.btsheet = scene_open(&d.scene, desktop_foot_sheet_place(d.scene.panel_at, scene_zoom_area(&d.scene), BTSHEET_WIDTH, h));
    if (d.btsheet != 0) {
        draw_bluetooth();
    }
}

/* One command for the Bluetooth service (btstatus.h). */
static void tell_bluetooth(const char *command) {
    static uint32_t serial;
    (void)btstatus_tell(BT_COMMANDS, 'd', serial++, command);
}

/* The pointer while the Bluetooth sheet is open. True when the sheet took
 * it: the row under it is picked out, and a press on the switch or on a
 * device goes to the service as a command. A press off the sheet closes it
 * and is then whatever it would have been. */
static bool bluetooth_pointer(int32_t x, int32_t y, uint32_t buttons) {
    struct canvas_rect at;
    bool fresh = (buttons & 1u) != 0 && (d.wm.buttons & 1u) == 0, on_sheet;
    char command[BTSHEET_COMMAND];
    uint32_t index = 0;
    enum btsheet_part part;
    if (d.btsheet == 0 || scene_place(&d.scene, d.btsheet, &at) != 0) {
        return false;
    }
    on_sheet = rect_overlaps(at, (struct canvas_rect){x, y, 1, 1});
    part = on_sheet ? btsheet_part_at(&d.panel_state.bt, x - at.x, y - at.y, &index) : BTSHEET_NOTHING;
    if (fresh && !on_sheet && status_icon_at(x, y) != PANEL_STATUS_BLUETOOTH) {
        close_bluetooth();
        return false;
    }
    if (fresh && btsheet_command(&d.panel_state.bt, part, index, command)) {
        tell_bluetooth(command);
    }
    if (part != d.bt_lit || index != d.bt_lit_index) {
        d.bt_lit = part, d.bt_lit_index = index;
        draw_bluetooth();
    }
    return on_sheet;
}

/* ── the Wi-Fi sheet (plan P1.9) ───────────────────────────────────────── */

#define SETTINGS_PROGRAM "/usr/bin/rio-settings"

static void close_wifi(void) {
    if (d.wifisheet != 0) {
        scene_close(&d.scene, d.wifisheet);
        d.wifisheet = 0;
    }
    d.wifi_lit = WIFISHEET_NOTHING;
}

static void draw_wifi(void) {
    int32_t h = wifisheet_height(&d.panel_state.wifi);
    wifisheet_draw(scene_surface(&d.scene, d.wifisheet), d.panel_state.font, &d.panel_state.wifi, d.wifi_lit, d.wifi_lit_index);
    scene_window_changed(&d.scene, d.wifisheet, (struct canvas_rect){0, 0, WIFISHEET_WIDTH, h});
}

/* The sheet opened; a fresh list of networks is asked of the service. */
static void open_wifi(void) {
    int32_t h = wifisheet_height(&d.panel_state.wifi);
    FILE *ask = fopen(WIFI_SCAN_PATH, "w");
    if (ask != NULL) {
        fclose(ask);
    }
    d.wifisheet = scene_open(&d.scene, desktop_foot_sheet_place(d.scene.panel_at, scene_zoom_area(&d.scene), WIFISHEET_WIDTH, h));
    if (d.wifisheet != 0) {
        draw_wifi();
    }
}

/* The Wi-Fi settings as their file has them. */
static struct wificonf wifi_settings(void) {
    char text[WIFI_CONF_BYTES * 2u] = "";
    FILE *f = fopen(WIFI_CONF_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return wificonf_parse(text, n);
}

/* The settings written for the service to follow: beside the file and
 * renamed over it, so that the service never reads half of them. */
static void write_wifi_settings(struct wificonf *conf) {
    char text[WIFI_CONF_BYTES];
    size_t n;
    FILE *f;
    conf->revision++;
    n = wificonf_format(conf, text);
    f = n != 0 ? fopen(WIFI_CONF_PATH ".new", "w") : NULL;
    if (f == NULL) {
        return;
    }
    if (fwrite(text, 1, n, f) == n && fclose(f) == 0) {
        (void)rename(WIFI_CONF_PATH ".new", WIFI_CONF_PATH);
    }
}

/* A press on the sheet done: the settings written, or System Settings
 * opened on its Wi-Fi view (and on a network, when one is named). */
static void wifi_press(enum wifisheet_part part, uint32_t index) {
    struct wificonf conf = wifi_settings();
    char name[WIFI_NAME];
    struct launch_entry settings = {.argv = {SETTINGS_PROGRAM, "wi-fi", name, NULL}};
    enum wifisheet_deed deed = wifisheet_press(&d.panel_state.wifi, part, index, &conf, name);
    if (deed == WIFISHEET_WRITE) {
        write_wifi_settings(&conf);
    } else if (deed == WIFISHEET_OPEN) {
        settings.argv[2] = name[0] != '\0' ? name : NULL;
        start(&settings);
        close_wifi();
    }
}

/* The pointer while the Wi-Fi sheet is open. True when the sheet took it:
 * the row under it is picked out, and a press does what wifi_press says. A
 * press off the sheet closes it and is then whatever it would have been. */
static bool wifi_pointer(int32_t x, int32_t y, uint32_t buttons) {
    struct canvas_rect at;
    bool fresh = (buttons & 1u) != 0 && (d.wm.buttons & 1u) == 0, on_sheet;
    uint32_t index = 0;
    enum wifisheet_part part;
    if (d.wifisheet == 0 || scene_place(&d.scene, d.wifisheet, &at) != 0) {
        return false;
    }
    on_sheet = rect_overlaps(at, (struct canvas_rect){x, y, 1, 1});
    part = on_sheet ? wifisheet_part_at(&d.panel_state.wifi, x - at.x, y - at.y, &index) : WIFISHEET_NOTHING;
    if (fresh && !on_sheet && status_icon_at(x, y) != PANEL_STATUS_WIFI) {
        close_wifi();
        return false;
    }
    if (fresh && part != WIFISHEET_NOTHING) {
        wifi_press(part, index);
    }
    if (d.wifisheet != 0 && (part != d.wifi_lit || index != d.wifi_lit_index)) {
        d.wifi_lit = part, d.wifi_lit_index = index;
        draw_wifi();
    }
    return on_sheet;
}

/* ── the volume sheet (Matt, 2026-12-30, plan P1.10) ───────────────────── */

static void close_volume(void) {
    if (d.volume != 0) {
        scene_close(&d.scene, d.volume);
        d.volume = 0;
    }
    d.volume_held = d.volume_link_lit = false;
}

/* The sheet's picture again: the master volume as the sound server has it now. */
static void draw_volume(void) {
    uint32_t percent = d.sound != NULL && mixer_serving(d.sound) ? mixer_master(d.sound) : 0u;
    volsheet_draw(scene_surface(&d.scene, d.volume), d.panel_state.font, percent, d.volume_link_lit);
    scene_window_changed(&d.scene, d.volume, (struct canvas_rect){0, 0, VOLSHEET_WIDTH, VOLSHEET_HEIGHT});
}

/* The sheet opened above the sound icon. The sound server's volumes are
 * attached the first time; without them the sheet opens on 0 and moves nothing. */
static void open_volume(void) {
    d.sound = d.sound != NULL ? d.sound : mixer_attach();
    d.volume = scene_open(&d.scene, volsheet_place(d.scene.panel_at, scene_zoom_area(&d.scene)));
    if (d.volume != 0) {
        draw_volume();
    }
}

/* A press on the panel's sound icon: the volume sheet opens, or closes
 * (it opened the mixer from 2026-12-24 until this sheet). */
static bool status_press(int32_t x, int32_t y) {
    enum panel_status which = panel_reachable(x, y) ? status_icon_at(x, y) : PANEL_STATUS_NONE;
    if (which == PANEL_STATUS_BLUETOOTH) {
        if (d.btsheet != 0) {
            close_bluetooth();
        } else {
            open_bluetooth();
        }
        return true;
    }
    if (which == PANEL_STATUS_WIFI) {
        if (d.wifisheet != 0) {
            close_wifi();
        } else {
            open_wifi();
        }
        return true;
    }
    if (which != PANEL_STATUS_SOUND) {
        return false;
    }
    if (d.volume != 0) {
        close_volume();
    } else {
        open_volume();
    }
    return true;
}

/* The slider under the pointer sets the master volume, while the button is down. */
static void volume_follow(int32_t x_in_sheet) {
    if (d.sound != NULL && mixer_serving(d.sound)) {
        mixer_set_master(d.sound, volsheet_percent_at(x_in_sheet));
    }
    draw_volume();
}

/* A fresh press with the sheet open that is not on its slider: on the link
 * System Settings' Sound view opens and the sheet closes (true: taken);
 * anywhere off the sheet and off the sound icon the sheet closes and the
 * press is whatever it would have been (false). */
static bool volume_press(enum volsheet_part part, bool on_sheet, int32_t x, int32_t y) {
    if (part == VOLSHEET_LINK_ROW) {
        start(launch_sound_settings());
        close_volume();
        return true;
    }
    if (!on_sheet && desktop_panel_status_at(d.scene.panel_at, x, y) != PANEL_STATUS_SOUND) {
        close_volume();
    }
    return on_sheet;
}

/* The pointer while the volume sheet is open. True when the sheet took it:
 * a press or a drag on the slider sets the volume; the link is picked out
 * under the pointer; other presses are `volume_press`'s. */
static bool volume_pointer(int32_t x, int32_t y, uint32_t buttons) {
    struct canvas_rect at;
    bool down = (buttons & 1u) != 0, fresh = down && (d.wm.buttons & 1u) == 0, on_sheet;
    enum volsheet_part part;
    if (d.volume == 0 || scene_place(&d.scene, d.volume, &at) != 0) {
        return false;
    }
    part = volsheet_part_at(x - at.x, y - at.y);
    on_sheet = rect_overlaps(at, (struct canvas_rect){x, y, 1, 1});
    d.volume_held = down && (d.volume_held || (fresh && part == VOLSHEET_SLIDER));
    if (d.volume_held) {
        volume_follow(x - at.x);
        return true;
    }
    if (fresh) {
        return volume_press(part, on_sheet, x, y);
    }
    if (d.volume_link_lit != (part == VOLSHEET_LINK_ROW)) {
        d.volume_link_lit = part == VOLSHEET_LINK_ROW;
        draw_volume();
    }
    return on_sheet;
}

/* A press on one of the panel's meters: the task manager opens on that
 * meter's tab (Matt, 2026-12-28). */
static bool meter_press(int32_t x, int32_t y) {
    const struct launch_entry *e = panel_reachable(x, y) ? launch_task_manager(desktop_panel_meter_at(d.scene.panel_at, x, y)) : NULL;
    if (e == NULL) {
        return false;
    }
    start(e);
    return true;
}

/* A fresh left press that is the launcher's: the Menu button (opens or
 * closes the menu), the open menu, the panel's sound icon, a desktop icon. */
static bool launcher_pressed(int32_t x, int32_t y, uint32_t buttons) {
    if ((buttons & 1u) == 0 || (d.wm.buttons & 1u) != 0) {
        return false;
    }
    if (wm_window_at(&d.scene, x, y) == 0 && desktop_on_menu_button(x, y)) {
        if (d.menu != 0) {
            close_menu();
        } else {
            open_menu();
        }
        return true;
    }
    if (d.menu != 0 && menu_press(x, y)) {
        return true;
    }
    return status_press(x, y) || meter_press(x, y) || icon_press(x, y);
}

/* Maximizing by the hand (Matt, 2026-12-23): a window let go with the
 * pointer at the screen's top fills the screen (`dragged`: what was being
 * dragged before this move); a maximized one pulled down by its tab is put
 * back, under the pointer, and goes on being dragged. */
static void zoom_by_drag(uint32_t dragged) {
    struct canvas_rect at;
    if (dragged != 0 && d.wm.dragging == 0 && d.wm.y <= ZOOM_TOP_EDGE && scene_place(&d.scene, dragged, &at) == 0) {
        scene_move(&d.scene, dragged, at.x, ZOOM_BACK_Y); /* where it comes back to: on the screen */
        zoom(dragged, true);
    } else if (d.wm.dragging != 0 && d.wm.y > ZOOM_PULL_AWAY && zoomed(d.wm.dragging)) {
        zoom(d.wm.dragging, false);
        scene_move(&d.scene, d.wm.dragging, d.wm.x - ZOOM_GRAB_X, d.wm.y - CHROME_TITLE_HEIGHT / 2);
        d.wm.grab_x = ZOOM_GRAB_X, d.wm.grab_y = CHROME_TITLE_HEIGHT / 2;
    }
}

static void on_pointer(void *ctx, int32_t x, int32_t y, uint32_t buttons) {
    uint32_t under = wm_window_at(&d.scene, x, y), dragged;
    (void)ctx;
    if (icon_menu_pointer(x, y, buttons) || icon_drag_pointer(x, y, buttons)) {
        d.wm.x = x, d.wm.y = y, d.wm.buttons = buttons; /* held: the release starts nothing */
        return;
    }
    if (volume_pointer(x, y, buttons) || bluetooth_pointer(x, y, buttons) || wifi_pointer(x, y, buttons) || launcher_pressed(x, y, buttons)) {
        d.wm.x = x, d.wm.y = y, d.wm.buttons = buttons; /* held: the release starts nothing */
        return;
    }
    if (close_pressed(under, x, y, buttons)) {
        d.wm.buttons = buttons; /* held: the release must not start anything */
        return;
    }
    dragged = d.wm.dragging;
    wm_pointer(&d.wm, &d.scene, x, y, buttons);
    zoom_by_drag(dragged);
    under = wm_window_at(&d.scene, d.wm.x, d.wm.y);
    if (d.wm.dragging == 0) {
        clients_pointer(&d.clients, under, d.wm.x, d.wm.y, buttons);
    }
    if (d.has_wayland) {
        wls_pointer(&d.wayland, d.wm.dragging == 0 ? under : 0u, d.wm.x, d.wm.y, d.wm.dragging == 0 ? buttons : 0u);
        wls_focus(&d.wayland, d.wm.focus);
    }
}

/* A Wayland program asks to move its window (a title bar it draws itself):
 * the window manager's drag, as from a tab. */
static bool begin_move(void *ctx, uint32_t window) {
    (void)ctx;
    return wm_begin_drag(&d.wm, &d.scene, window);
}

/* **A key to the picture**, timed here: from the moment a press was read
 * to the end of the frame in which its window's program had drawn again and
 * that drawing was composed and shown. Only the first press is timed while
 * one is waited for. What it leaves out is before displayd: the keyboard's
 * own polling and the kernel's thread for it. */
static void key_taken(bool down) {
    if (down && d.key_waits_for == 0 && d.wm.focus != 0) {
        d.key_waits_for = d.wm.focus, d.key_at = now(), d.key_damages = clients_damages_of(&d.clients, d.wm.focus);
    }
}

/* At a frame's end: the window the key went to has drawn since, and this
 * frame showed it. A key that draws nothing (a modifier) is given up after
 * a second. */
static void key_shown(void) {
    double took = now() - d.key_at;
    if (d.key_waits_for == 0) {
        return;
    }
    if (clients_damages_of(&d.clients, d.key_waits_for) != d.key_damages) {
        d.stats.keys++, d.stats.key_total += took;
        d.stats.key_worst = took > d.stats.key_worst ? took : d.stats.key_worst;
        d.key_waits_for = 0;
    } else if (took > 1.0) {
        d.key_waits_for = 0;
    }
}

/* Keys go to the focused window: a program's, or the demo's. */
static void on_key(void *ctx, uint32_t keysym, bool down) {
    uint32_t slot, handle;
    (void)ctx;
    if (desktop_key(keysym, down) || (down && icon_menu_takes_key(keysym)) || (down && d.menu != 0 && menu_takes_key(keysym))) {
        return;
    }
    if (clients_owner(&d.clients, d.wm.focus, &slot, &handle)) {
        clients_key(&d.clients, d.wm.focus, keysym, down);
        key_taken(down);
    } else if (d.has_wayland && wls_owner(&d.wayland, d.wm.focus)) {
        wls_key(&d.wayland, keysym, down);
    } else if (down && d.has_demo) {
        demo_key(&d.demo, &d.scene, d.wm.focus, keysym);
    }
}

static bool alive(uint32_t pid) {
    return pid != 0 && (kill((pid_t)pid, 0) == 0 || errno == EPERM);
}

static void shared_wake(_Atomic uint32_t *word) {
    (void)syscall(SYS_futex, word, FUTEX_WAKE, INT_MAX, NULL, NULL, 0); /* not private: another program waits */
}

static void fresh_surface(uint32_t slot, uint32_t offset, uint32_t bytes) {
    client_areas_fresh(&d.areas, slot, offset, bytes);
}

/* Programs' windows, when the policy gives displayd the window areas. */
static void serve_programs(void) {
    const struct clients_ports ports = {.alive = alive, .wake = shared_wake, .fresh = fresh_surface, .fullscreen = fullscreen};
    bool on = client_areas_map(&d.areas);
    clients_init(&d.clients, on ? d.areas.control : NULL, d.areas.surface, &d.scene, d.panel_state.font, ports);
    clients_look(&d.clients, d.look); /* the look was taken before there was anybody to tell */
    fprintf(stderr, "displayd: %s\n", on ? "programs' windows from " WINDOW_CONTROL_DEVICE : "no programs' windows");
}

/* The USB keyboard's and mouse's records: the pointer moves from where the
 * window manager has it, so the ring's and theirs are one pointer. */
static void take_hid(const struct input_handler *handler) {
    if (d.hid_fd < 0) {
        return;
    }
    d.hid.x = d.wm.x, d.hid.y = d.wm.y;
    d.hid.width = (int32_t)d.screen.fb.width, d.hid.height = (int32_t)d.screen.fb.height;
    (void)hid_drain(d.hid_fd, &d.hid, handler);
}

static void tell_a_pad(void *ctx, uint32_t front, uint32_t n, const struct pad *p) {
    (void)ctx;
    clients_pad(&d.clients, front, n, p);
}

/* The game controllers: what changed since the last frame goes to the
 * focused window. The area is looked for again each few seconds until the
 * policy gives it (the pad service may be installed after the desktop). */
static void take_pads(void) {
    static uint32_t frames;
    if (d.pads.area == NULL && frames++ % 256u == 0) {
        d.pads.area = pads_open(false);
    }
    (void)padwatch_look(&d.pads, d.wm.focus, tell_a_pad, NULL);
}

/* The topmost window's id; 0 with none. */
static uint32_t top_window(void) {
    return d.scene.windows != 0 ? d.scene.window[d.scene.order[d.scene.windows - 1u]].id : 0u;
}

/* Whether a window opened or closed since this last looked: the taskbar is
 * drawn again at once, not at its next second (a closed window's plate
 * stayed, and looked as if it wanted a second press on its close mark). */
static bool windows_changed(void) {
    uint32_t top = top_window();
    bool changed = d.scene.windows != d.windows_seen || top != d.top_seen; /* another on top: the panel lights its row */
    d.windows_seen = d.scene.windows, d.top_seen = top;
    return changed;
}

/* ── the status icons' tips ─────────────────────────────────────────────────── */

#define TIP_REST_S 0.4 /* how long the pointer rests on an icon before its tip shows */

static void close_tip(void) {
    if (d.tip != 0) {
        scene_close(&d.scene, d.tip);
        d.tip = 0;
    }
}

/* Which status icon the pointer is on now, and since when: a change takes
 * the tip down. */
static void note_hover(void) {
    enum panel_status over = panel_reachable(d.wm.x, d.wm.y) ? status_icon_at(d.wm.x, d.wm.y) : PANEL_STATUS_NONE;
    if (over != d.tip_over) {
        d.tip_over = over, d.tip_since = now();
        close_tip();
    }
}

/* The tip of the icon the pointer has rested on: what the panel last
 * sampled for it (the address; whether a sound server runs). */
static void show_tip_when_rested(void) {
    const char *const texts[] = {d.panel_state.net_text, d.panel_state.sound_text, d.panel_state.bt_text, d.panel_state.wifi_text};
    const char *text = d.tip_over >= 0 ? texts[d.tip_over] : "";
    struct canvas_rect at;
    if (d.tip != 0 || d.tip_over == PANEL_STATUS_NONE || now() - d.tip_since < TIP_REST_S) {
        return;
    }
    at = desktop_tip_place(d.scene.panel_at, d.tip_over, desktop_tip_text_width(d.panel_state.font, text), d.back.width);
    d.tip = scene_open(&d.scene, at);
    if (d.tip != 0) {
        desktop_tip_draw(scene_surface(&d.scene, d.tip), d.panel_state.font, text);
        scene_window_changed(&d.scene, d.tip, (struct canvas_rect){0, 0, at.w, at.h});
    }
}

/* Keys follow the top: a window that just opened takes them without a click,
 * and when the one that had them closes, the next one down does. The Menu
 * takes none. */
static void keys_follow_the_top(void) {
    uint32_t top = top_window();
    if (top == d.keys_top) {
        return;
    }
    d.keys_top = top;
    if ((top != d.menu && top != d.submenu && top != d.tip && top != d.notice) || top == 0) {
        d.wm.focus = top;
        if (d.has_wayland) {
            wls_focus(&d.wayland, top);
        }
    }
}

/* Motion from the ring (a mouse a program serves, such as a Bluetooth one):
 * moved from where the window manager has the pointer, exactly as the USB
 * mouse's records are, so every mouse moves the one pointer. */
static void on_motion(void *ctx, int32_t dx, int32_t dy, uint32_t buttons, int32_t wheel) {
    static const struct input_handler absolute = {on_pointer, on_key, NULL, NULL};
    const struct hid_record r = {.kind = HID_POINTER, .dx = dx, .dy = dy, .buttons = buttons, .wheel = wheel};
    (void)ctx;
    d.hid.x = d.wm.x, d.hid.y = d.wm.y;
    d.hid.width = (int32_t)d.screen.fb.width, d.hid.height = (int32_t)d.screen.fb.height;
    hid_apply(&d.hid, &r, &absolute);
}

static void take_input(void) {
    static const struct input_handler handler = {on_pointer, on_key, NULL, on_motion};
    uint32_t top = top_window();
    (void)input_drain(&d.input, &handler);
    take_hid(&handler);
    take_pads();
    if (top_window() != top) {
        update_panel(); /* a window was raised: the panel's active button follows */
    }
}

/* ── a dragged window on the overlay plane (plan E4.7) ─────────────────────── */

/* The dragged window, as composed on the screen now, lifted onto the overlay
 * plane and taken out of the composition: from here its moves are the
 * plane's position, and nothing is drawn. */
static void lift(uint32_t id) {
    struct canvas_rect at;
    struct canvas shown = d.back; /* the picture on the screen: the back buffer, or with flips the buffer shown */
    (void)gpu_shown(&d.gpu, &shown);
    if (scene_place(&d.scene, id, &at) != 0 || !screen_lift(&d.screen, &shown, canvas_clip(&d.back, at), at.x, at.y)) {
        return;
    }
    scene_hide(&d.scene, id, true);
    d.lifted = id;
}

/* Back into the composition where it now is; the plane is taken down after
 * that frame is shown, so the window is never missing from the screen. */
static void drop(void) {
    scene_hide(&d.scene, d.lifted, false);
    d.lifted = 0;
}

/* Moves the plane to where the dragged window now is, and says whether the
 * window must come back into the composition instead: its drag ended, it is
 * gone, or the plane cannot follow it (off the screen's edge). */
static bool lift_ends(void) {
    struct canvas_rect at;
    return d.wm.dragging != d.lifted || scene_place(&d.scene, d.lifted, &at) != 0 ||
           !screen_lift_move(&d.screen, at.x, at.y);
}

static void follow_the_drag(void) {
    if (d.lifted != 0 && lift_ends()) {
        drop();
    } else if (d.lifted == 0 && d.wm.dragging != 0) {
        lift(d.wm.dragging);
    }
}

static void usage(void) {
    fprintf(stderr, "usage: displayd [-f framebuffer] [-s seconds] [-r frames a second] [-t font.ttf] [-k keymap.xkb] [-P] [-L] [-d] [-g]\n"
                    "  RIO's display server: the desktop, programs' windows and Wayland clients' on the framebuffer.\n"
                    "  defaults: -f /dev/fb0 -s 0 (for ever) -r 60 -t " DEFAULT_FONT " -k " DEFAULT_KEYMAP "\n");
}

/* A number with nothing after it, or -1 (every option here is at least 0). */
static double number(const char *text) {
    char *end = NULL;
    double v = strtod(text, &end);
    return end != text && *end == '\0' && v >= 0.0 && v < 1e9 ? v : -1.0;
}

static int parse(int argc, char **argv, struct options *o) {
    int c;
    *o = (struct options){"/dev/fb0", DEFAULT_FONT, DEFAULT_KEYMAP, 0.0, 60, false, false, false, false};
    while ((c = getopt(argc, argv, "f:s:r:t:k:PLdgh")) != -1) {
        switch (c) {
        case 'f': o->fb = optarg; break;
        case 't': o->font = optarg; break;
        case 'k': o->keymap = optarg; break;
        case 'P': o->no_planes = true; break;
        case 'L': o->lift = true; break;
        case 'd': o->demo = true; break;
        case 'g': o->gpu = true; break;
        case 's': o->seconds = number(optarg); break;
        case 'r': o->rate = (int)number(optarg); break;
        default: return -1;
        }
    }
    return optind == argc && o->seconds >= 0.0 && o->rate > 0 && o->rate <= 240 ? 0 : -1;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The last vsync and the display's rate, as the looking thread read them from the kernel a second
 * ago at most (each one word: no lock). 0: not known, and nothing waits for the beam. */
static _Atomic uint64_t beam_vsync_us;
static _Atomic uint32_t beam_refresh_mhz;
static uint64_t beam_waits, beam_waited_us; /* rectangles that waited for the beam, and for how long in all */

/* **With flips, /dev/fb0 is not what the screen shows**, and vncd (and a screenshot) read /dev/fb0:
 * once a second the looking thread copies the buffer on the screen into it. Slow memory to read (it
 * is past the caches) and nothing waits for it: a remote view is a second behind, the monitor is not.
 * The buffer may be flipped away or drawn into meanwhile: a mirror with a seam for one second. */
static void mirror_what_is_shown(void) {
    struct canvas shown;
    if (!gpu_shown(&d.gpu, &shown) || d.screen.fb.px == NULL) {
        return;
    }
    for (int32_t y = 0; y < shown.height && y < d.screen.fb.height; y++) {
        memcpy(d.screen.fb.px + (size_t)y * (size_t)d.screen.fb.stride, shown.px + (size_t)y * (size_t)shown.stride,
               (size_t)(shown.width < d.screen.fb.width ? shown.width : d.screen.fb.width) * 4u);
    }
    screen_told_all(&d.screen);
}

/* **A faster mirror, for a test that reads the screen** (DISPLAYD_MIRROR_MS,
 * unset in ordinary use): the buffer on the screen copied into /dev/fb0
 * every so many milliseconds by a thread of its own, so that a program can
 * sample what was shown many times a second (tests/video/barsample: a film
 * whose every frame carries its number must never be seen going backwards).
 * The thread lives as long as displayd; it reads what the looking thread's
 * mirror reads and writes nothing else. */
static void *mirror_often(void *milliseconds) {
    long ms = (long)(intptr_t)milliseconds;
    for (;;) {
        mirror_what_is_shown();
        nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000L}, NULL);
    }
    return NULL;
}

static void start_the_test_mirror(void) {
    const char *asked = getenv("DISPLAYD_MIRROR_MS");
    long ms = asked != NULL ? atol(asked) : 0;
    pthread_t thread;
    if (ms >= 5 && ms <= 1000 && pthread_create(&thread, NULL, mirror_often, (void *)(intptr_t)ms) == 0) {
        (void)pthread_detach(thread);
    }
}

/* /proc/display's two lines about the beam, read by the looking thread. DISPLAYD_NO_BEAM: never
 * (the control: frames are copied whenever they are finished, as before 2026-12-28). */
static void look_at_the_beam(void) {
    char line[96];
    unsigned long long last = 0;
    unsigned mhz = 0;
    FILE *f = getenv("DISPLAYD_NO_BEAM") == NULL ? fopen("/proc/display", "r") : NULL;
    while (f != NULL && fgets(line, sizeof line, f) != NULL) {
        (void)sscanf(line, "vsync_last_us: %llu", &last);
        (void)sscanf(line, "refresh_mhz: %u", &mhz);
    }
    if (f != NULL) {
        fclose(f);
    }
    atomic_store(&beam_refresh_mhz, mhz);
    atomic_store(&beam_vsync_us, last);
}

/* A finished rectangle to the screen, when the beam is not in it (beam.h). */
static void show(void *ctx, struct canvas_rect r) {
    struct timespec t;
    struct beam b = {atomic_load(&beam_vsync_us), atomic_load(&beam_refresh_mhz), d.back.height};
    uint32_t wait;
    clock_gettime(CLOCK_MONOTONIC, &t);
    wait = beam_wait_us(&b, (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u, r.y, r.h);
    if (wait != 0u) {
        struct timespec nap = {0, (long)wait * 1000L};
        (void)nanosleep(&nap, NULL);
        beam_waits++, beam_waited_us += wait;
    }
    screen_show(ctx, &d.back, r);
}

static bool make_screen_canvas(struct canvas *c, int32_t w, int32_t h) {
    c->px = calloc((size_t)w * (size_t)h, sizeof *c->px);
    c->width = w, c->height = h, c->stride = w;
    return c->px != NULL;
}

/* ── leaving: "Restarting", "Shutting down" (Matt, 2026-12-23) ─────────────── */

/* What the leaving file asks for, as it is now. */
static enum desktop_leaving leaving_now(void) {
    char text[DESKTOP_LEAVING_BYTES];
    FILE *f = fopen(DESKTOP_LEAVING_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return desktop_leaving_parse(text, n);
}

/* The boot screen's frame over the back canvas, and its rows [first,
 * first + count) made opaque (the boot screen writes XRGB) and shown. */
static void show_leaving_rows(uint32_t first, uint32_t count) {
    for (uint32_t y = first; y < first + count; y++) {
        for (int32_t x = 0; x < d.back.width; x++) {
            d.back.px[(int32_t)y * d.back.stride + x] |= 0xff000000u;
        }
    }
    screen_show(&d.screen, &d.back, (struct canvas_rect){0, (int32_t)first, d.back.width, (int32_t)count});
}

/* The whole screen given to the boot screen again, saying the words: the
 * logo, the line and the bar (kernel/src/core/bootlogo.h), so the machine
 * leaves as it came. No window, no panel after this (d.leaving). */
static void farewell(enum desktop_leaving asked) {
    enum desktop_leaving why = d.leaving ? DESKTOP_STAYING : asked;
    if (why != DESKTOP_STAYING) {
        gpu_stop_flipping(&d.gpu); /* the leaving screen is drawn into /dev/fb0: that picture back on the screen first */
    }
    enum bootlogo_status says = why == DESKTOP_RESTARTING ? BOOTLOGO_RESTARTING : BOOTLOGO_SHUTTING_DOWN;
    const struct bootlogo_frame f = {d.back.px, (uint32_t)d.back.width, (uint32_t)d.back.height, (uint32_t)d.back.stride};
    if (why != DESKTOP_STAYING && bootlogo_draw_saying(&f, 0, says)) {
        show_leaving_rows(0, f.height);
        d.leaving = true;
    }
}

/* The farewell's bar moved on: its blocks run back and forth, ten steps a
 * second, as at boot. */
static void farewell_step(double t) {
    const struct bootlogo_frame f = {d.back.px, (uint32_t)d.back.width, (uint32_t)d.back.height, (uint32_t)d.back.stride};
    uint32_t step = (uint32_t)(t * 10.0);
    if (step != d.leaving_step) {
        struct bootlogo_rows rows = bootlogo_draw_bar(&f, step);
        show_leaving_rows(rows.first, rows.count);
        d.leaving_step = step;
    }
}

/* ── arriving: the boot screen fades into the desktop (Matt, 2026-12-23) ───── */

#define FADE_STEPS 14u
#define FADE_STEP_NS 30000000L /* 0.42 s for the whole fade */
#define FADE_WAIT_NS 250000000L /* the boot screen fills its bar within a beat (0.1 s) of the screen being opened: let it show */

/* A composition that is shown by nobody: it lands in the back canvas. */
static void keep(void *ctx, struct canvas_rect r) {
    (void)ctx, (void)r;
}

/* `n` pixels of `from` and `to` mixed into `out`: `share` of 256 is `to`'s. */
static void mix_pixels(uint32_t *out, const uint32_t *from, const uint32_t *to, size_t n, uint32_t share) {
    for (size_t i = 0; i < n; i++) {
        uint32_t rb = ((from[i] & 0x00ff00ffu) * (256u - share) + (to[i] & 0x00ff00ffu) * share) >> 8;
        uint32_t g = ((from[i] & 0x0000ff00u) * (256u - share) + (to[i] & 0x0000ff00u) * share) >> 8;
        out[i] = 0xff000000u | (rb & 0x00ff00ffu) | (g & 0x0000ff00u);
    }
}

/* What the screen shows now (the boot screen, at a start) fades into the
 * desktop's first picture, after a moment in which the boot screen shows
 * its bar full. Without memory for it the desktop just appears. */
static void fade_in(void) {
    size_t n = (size_t)d.back.stride * (size_t)d.back.height;
    uint32_t *from = malloc(n * 4u), *mixed = malloc(n * 4u);
    struct canvas shown = {mixed, d.back.width, d.back.height, d.back.stride};
    const struct timespec step = {0, FADE_STEP_NS};
    if (from != NULL && mixed != NULL && d.screen.fb.stride == d.back.stride && d.screen.fb.height == d.back.height) {
        (void)nanosleep(&(struct timespec){0, FADE_WAIT_NS}, NULL);
        memcpy(from, d.screen.fb.px, n * 4u);
        (void)scene_compose(&d.scene, keep, NULL);
        for (uint32_t k = 1; k <= FADE_STEPS; k++) {
            mix_pixels(mixed, from, d.back.px, n, k * 256u / FADE_STEPS);
            screen_show(&d.screen, &shown, (struct canvas_rect){0, 0, d.back.width, d.back.height});
            (void)nanosleep(&step, NULL);
        }
    }
    free(from), free(mixed);
}

/* The taskbar: the demo's windows, programs', Wayland clients', the topmost lit. */
static void tasks_now(void) {
    uint32_t top = top_window();
    d.panel_state.tasks = 0, d.panel_state.active = PANEL_TASKS_MAX;
    if (d.has_demo) {
        demo_tasks(&d.demo, &d.scene, &d.panel_state);
    }
    clients_tasks(&d.clients, &d.panel_state, top);
    if (d.has_wayland) {
        wls_tasks(&d.wayland, &d.panel_state, top);
    }
}

static uint32_t pid_of_window(uint32_t id) {
    uint32_t pid = clients_pid(&d.clients, id);
    return pid != 0 || !d.has_wayland ? pid : wls_pid(&d.wayland, id);
}

/* The open windows said in a file for whoever asks (the task manager's
 * Applications tab), written only when the list is another one. */
static void say_the_windows(void) {
    static char said[2048];
    char now[sizeof said];
    FILE *f;
    (void)panel_windows_text(&d.panel_state, pid_of_window, now, sizeof now);
    if (strcmp(now, said) == 0) {
        return;
    }
    f = fopen(WINDOW_LIST_PATH, "w");
    if (f != NULL) {
        fputs(now, f);
        fclose(f);
        memcpy(said, now, sizeof said);
    }
}

/* The date as the panel writes it: "Thu Dec 17, 2026". */
static void date_of(const struct tm *tm, char *out, size_t room) {
    char day[8], month[8];
    strftime(day, sizeof day, "%a", tm);
    strftime(month, sizeof month, "%b", tm);
    snprintf(out, room, "%s %s %d, %d", day, month, tm->tm_mday, tm->tm_year + 1900);
}

#define PANEL_ITEMS 768u
#define PANEL_WORDS 4096u

/* The panel's content said as a list over the glass kept beside it, and nothing rasterised (plan
 * E2.17): the GPU draws the glass's picture and the list. False when it cannot be said (no GPU, a
 * font that is not the system's, more than the list holds): the caller draws pixels. */
static bool say_the_panel(bool glass_changed) {
    static struct canvas_item items[PANEL_ITEMS];
    static char words[PANEL_WORDS];
    if (!d.gpu_on || !d.font_known || d.panel_glass.px == NULL || getenv("DISPLAYD_PANEL_PIXELS") != NULL) {
        return false;
    }
    canvas_list_init(&d.panel_said, items, PANEL_ITEMS, words, PANEL_WORDS);
    canvas_saying(&d.panel_said, &d.panel);
    canvas_saying_only(true);
    desktop_panel_content(&d.panel, &d.panel_state);
    canvas_saying(NULL, NULL);
    if (d.panel_said.dropped != 0) {
        return false;
    }
    scene_say_panel(&d.scene, &d.panel_glass, &d.panel_said, glass_changed);
    return true;
}

/* The whole panel: its glass drawn again and its content said, or all of it as pixels. */
static void draw_the_panel(void) {
    if (d.gpu_on && d.panel_glass.px != NULL) {
        desktop_panel_glass(&d.panel_glass, &d.blurred, d.scene.panel_at);
    }
    if (!say_the_panel(true)) {
        scene_say_panel(&d.scene, NULL, NULL, false);
        desktop_panel(&d.panel, &d.blurred, d.scene.panel_at, &d.panel_state);
    }
}

/* The sheets and the tip that stand by the panel's foot, closed. */
static void close_the_panels_sheets(void) {
    close_bluetooth();
    close_wifi();
    close_volume();
    close_tip();
}

/* The panel made as tall as its rows ask (Matt, 2026-12-30: a tab that
 * "grows with amount of windows being opened"): its pictures are the same
 * memory, made for the tallest, and the screen under what it no longer
 * covers is shown anew. */
static void size_the_panel(void) {
    int32_t h = desktop_panel_height(d.panel_state.tasks, d.back.height);
    struct canvas_rect was = d.scene.panel_at;
    if (h == was.h) {
        return;
    }
    d.scene.panel_at.h = d.panel.height = h;
    d.panel_glass.height = d.panel_glass.px != NULL ? h : d.panel_glass.height;
    close_the_panels_sheets(); /* they stand by its foot, which moved */
    scene_damage(&d.scene, was);
}

/* The panel redrawn: the time and date now, the meters, the taskbar. */
static void update_panel(void) {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    d.panel_state.hour = tm.tm_hour, d.panel_state.minute = tm.tm_min;
    date_of(&tm, d.panel_state.date, sizeof d.panel_state.date);
    tasks_now();
    say_the_windows();
    size_the_panel();
    draw_the_panel();
    scene_damage_from(&d.scene, d.scene.panel_at, d.scene.panel_under ? -1 : (int32_t)SCENE_WINDOWS_MAX);
}

/* gpu.h's question: which connection's surface area do these pixels lie in? */
static int surface_area_of(void *unused, const uint32_t *px, uint64_t *offset) {
    (void)unused;
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        const uint32_t *base = d.areas.surface[i];
        if (base != NULL && d.areas.surface_fd[i] >= 0 && px >= base && px < base + WINDOW_SURFACE_BYTES / 4u) {
            *offset = (uint64_t)(px - base) * 4u;
            return d.areas.surface_fd[i];
        }
    }
    return -1;
}

/* The back buffer: in its named area when the GPU is to compose and the area
 * is there (the GPU then draws straight into it), ordinary memory otherwise. */
static bool make_back_buffer(const struct options *o, int32_t w, int32_t h) {
    if (o->gpu && back_area_open(&d.back_area, w, h)) {
        d.back = (struct canvas){d.back_area.px, w, h, w};
        return true;
    }
    return make_screen_canvas(&d.back, w, h);
}

/* The screen, the scene over its wallpaper, the font, the panel and the demo
 * windows. 0, or -1. */
static int bring_up_desktop(const struct options *o) {
    int32_t w, h;
    if (screen_open(&d.screen, o->fb) != 0) {
        fprintf(stderr, "displayd: %s: %s\n", o->fb, strerror(errno));
        return -1;
    }
    w = d.screen.fb.width, h = d.screen.fb.height;
    if (!make_back_buffer(o, w, h) || wallpaper_own(w, h, &d.wallpaper, &d.blurred) != 0) {
        return -1;
    }
    scene_init(&d.scene, d.back, &d.wallpaper);
    d.gpu_on = o->gpu;
    gpu_open(&d.gpu, d.back_area.px != NULL ? &d.back_area : NULL);
    gpu_share_surfaces(&d.gpu, surface_area_of, NULL);
    fprintf(stderr, "displayd: composing %s\n", d.gpu_on ? "on the GPU (the accelerant)" : "on a processor");
    d.scene.clock = now;
    d.scene.veil = DESKTOP_WINDOW_VEIL;
    d.scene.panel_at = desktop_panel_at(w, h);
    if (load_font(o->font)) {
        d.font_known = canvas_font_is(&d.font, o->font);
        d.panel_state.font = &d.font;
        take_the_desktop_folder(w, h);
        desktop_icons(&d.wallpaper, &d.font);
        desktop_menu_tab(&d.wallpaper, &d.font);
    } else {
        fprintf(stderr, "displayd: no font at %s: no text\n", o->font);
    }
    d.has_demo = o->demo, d.icon = -1, d.grabbed = -1, d.icon_sub_of = -1, d.tip_over = PANEL_STATUS_NONE;
    (void)make_screen_canvas(&d.panel_glass, d.scene.panel_at.w, d.scene.panel_at.h); /* without it the panel stays pixels */
    if (!make_screen_canvas(&d.panel, d.scene.panel_at.w, d.scene.panel_at.h) || /* both as tall as the screen: the panel grows into them */
        (d.has_demo && demo_open(&d.demo, &d.scene, d.panel_state.font) != 0)) {
        return -1;
    }
    (void)unlink(DESKTOP_LEAVING_PATH); /* a stale one, from the boot before */
    (void)signal(SIGCHLD, SIG_IGN); /* started programs are not waited for */
    (void)mkdir(RUNTIME_DIR, 0700);
    (void)setenv("XDG_RUNTIME_DIR", RUNTIME_DIR, 0); /* what started programs inherit */
    (void)setenv("HOME", "/root", 0);
    d.scene.panel = &d.panel;
    d.scene.panel_under = true; /* windows may cover it; the Windows key brings it up (Matt, 2026-12-23) */
    sysmeter_init(&d.meters, &d.panel_state);
    sysmeter_sample(&d.meters, &d.panel_state, now());
    use_the_programs_own_icons();
    start_looking();
    take_settings(); /* before the first picture: the wallpaper somebody chose, not the desktop's own for a second */
    update_panel();
    return 0;
}

/* The user's settings (desktop_settings.h), read when the file changed (or
 * went, which is the defaults again): the clock's form and the windows'
 * frosting. Looked at once a second. */
/* The desktop's own drawn wallpaper and its blurred copy made anew, in place
 * of the ones there are. False without memory: those stay. */
static bool own_wallpaper(void) {
    struct canvas wallpaper = {0}, blurred = {0};
    if (wallpaper_own(d.back.width, d.back.height, &wallpaper, &blurred) != 0) {
        return false;
    }
    free(d.wallpaper.px), free(d.blurred.px);
    d.wallpaper = wallpaper, d.blurred = blurred;
    return true;
}

/* The wallpaper there is now shown: the icons and the Menu's tab drawn on
 * it again, and everything drawn anew (every window's glass frosts it). */
static void show_wallpaper(void) {
    desktop_icon_selected(d.icon);
    desktop_icons(&d.wallpaper, d.panel_state.font);
    desktop_menu_tab(&d.wallpaper, d.panel_state.font);
    scene_damage(&d.scene, (struct canvas_rect){0, 0, d.back.width, d.back.height});
    update_panel();
}

#define THEME_STEP_MINUTES 10u /* how often a live theme's picture is made anew */
#define THEMED "\x01live"       /* wallpaper_path while a live theme draws it: no file's path */
#define THEME_MINUTE_PATH "/run/rio-theme-minute"

/* The minute of the day by the clock the panel shows. A number in
 * /run/rio-theme-minute stands in for it: a way to see a theme at another
 * time of day (nothing writes that file but a person trying things). */
/* The theme the desktop follows, for the looking thread, and the picture
 * that thread made for a new step of the clock: taken by the frame's thread
 * (NULL: none waiting). An exchange each way, no lock. */
static _Atomic int wanted_theme;
static _Atomic(struct theme_picture *) picture_made;

static uint32_t minute_of_the_day(void) {
    time_t t = time(NULL);
    struct tm tm;
    unsigned pretended = 0;
    FILE *f = fopen(THEME_MINUTE_PATH, "r");
    bool given = f != NULL && fscanf(f, "%u", &pretended) == 1;
    if (f != NULL) {
        fclose(f);
    }
    localtime_r(&t, &tm);
    return given ? pretended % THEME_DAY_MINUTES : (uint32_t)(tm.tm_hour * 60 + tm.tm_min);
}

/* How things are drawn from now: a live theme's look (its shade on the
 * glass, dark or not), or plain day for NULL. The programs are told when it
 * changed, and every window's glass is made again in the shade. */
static void take_look(const struct theme_look *look) {
    d.look = look != NULL ? look_word(look->dark, look->shade) : 0;
    if (look_take(d.look)) {
        clients_look(&d.clients, d.look);
    }
    scene_set_veil(&d.scene, look_glass((uint8_t)d.veil));
}

/* The wallpaper as the settings name it (Matt, 2026-12-24: a picture
 * chosen in System Settings): the picture file filling the screen, or the
 * desktop's own for no path and for a file that is not a picture it can
 * read, which is said. Then the icons and the Menu's tab drawn on it again,
 * and everything shown anew: every window's glass frosts the new picture. */
static void take_wallpaper(const char *path) {
    struct canvas picture = {0};
    bool shown = false;
    take_look(NULL);
    if (strcmp(path, d.wallpaper_path) == 0) {
        return;
    }
    snprintf(d.wallpaper_path, sizeof d.wallpaper_path, "%s", path);
    if (path[0] != '\0' && picture_load(path, &picture) == 0) {
        shown = wallpaper_from(&picture, &d.wallpaper, &d.blurred) == 0;
        free(picture.px);
    } else if (path[0] != '\0') {
        fprintf(stderr, "displayd: %s is not a picture that can be read: the desktop's own wallpaper\n", path);
    }
    if (!shown && !own_wallpaper()) {
        return;
    }
    show_wallpaper();
}

/* The live theme followed (Matt, 2026-12-24): its picture for this time of
 * day made anew when the clock has moved a step on, or at once when
 * `afresh` (the theme was just chosen), and its shade and darkness taken by
 * the glass and passed to the programs. Looked at once a second. */
/* A live theme's picture, made: by the frame's thread when the theme was
 * just chosen, by the looking thread when the clock moved a step on. */
struct theme_picture {
    enum theme theme;
    uint32_t step;
    struct theme_look look;
    struct canvas wallpaper, blurred;
};

/* The picture of `theme` at `minute`, or NULL without memory. */
static struct theme_picture *make_theme_picture(enum theme theme, uint32_t minute, int32_t width, int32_t height) {
    struct theme_picture *p = calloc(1, sizeof *p);
    if (p == NULL) {
        return NULL;
    }
    p->theme = theme, p->step = minute / THEME_STEP_MINUTES, p->look = theme_look_at(theme, minute);
    if (wallpaper_live(&p->look, width, height, &p->wallpaper, &p->blurred) != 0) {
        free(p);
        return NULL;
    }
    return p;
}

static void drop_theme_picture(struct theme_picture *p) {
    if (p != NULL) {
        free(p->wallpaper.px), free(p->blurred.px);
        free(p);
    }
}

/* The picture becomes the desktop's, if it is still of the theme chosen. */
static void put_theme_picture(struct theme_picture *p) {
    if (p == NULL || p->theme != d.theme) {
        drop_theme_picture(p);
        return;
    }
    free(d.wallpaper.px), free(d.blurred.px);
    d.wallpaper = p->wallpaper, d.blurred = p->blurred, d.theme_step = p->step;
    snprintf(d.wallpaper_path, sizeof d.wallpaper_path, "%s", THEMED);
    take_look(&p->look);
    show_wallpaper();
    free(p);
}

/* The theme just chosen (or the zone just changed) shown at once: made
 * here, in the frame, as the user is waiting for it. Every later step's
 * picture comes from the looking thread (`take_the_look`). */
static void follow_theme(bool afresh) {
    atomic_store(&wanted_theme, (int)d.theme);
    if (afresh && d.theme != THEME_NONE) {
        put_theme_picture(make_theme_picture(d.theme, minute_of_the_day(), d.back.width, d.back.height));
    }
}

/* The time zone changed (System Settings wrote /etc/localtime anew): the
 * clock and a live theme go by the new one at once. Looked at once a
 * second. */
static void take_zone(void) {
    struct stat st = {0};
    time_t changed = stat("/etc/localtime", &st) == 0 ? st.st_mtime : 0;
    if (changed == d.zone_changed) {
        return;
    }
    d.zone_changed = changed;
    desktop_zone_reload();
    update_panel();
    follow_theme(true);
}

static void take_settings(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    struct desktop_settings s = desktop_settings_defaults();
    struct stat st = {0};
    FILE *f;
    size_t n = 0;
    bool there = stat(DESKTOP_SETTINGS_PATH, &st) == 0;
    if (there && st.st_mtime == d.settings_changed && st.st_size == d.settings_size) {
        return;
    }
    d.settings_changed = there ? st.st_mtime : 0, d.settings_size = there ? st.st_size : 0;
    f = there ? fopen(DESKTOP_SETTINGS_PATH, "r") : NULL;
    if (f != NULL) {
        n = fread(text, 1, sizeof text, f);
        fclose(f);
    }
    s = desktop_settings_parse(text, n);
    d.panel_state.clock12 = s.clock12;
    d.veil = s.veil, d.theme = theme_named(s.theme);
    if (d.theme == THEME_NONE) {
        take_wallpaper(s.wallpaper);
    } else {
        follow_theme(true);
    }
}

/* The cursor, the input ring, programs' windows and the Wayland server, each
 * where there is one: none of them is needed for the desktop to come up. */
static void bring_up_serving(const struct options *o) {
    d.screen.no_cursor_plane = o->no_planes;
    d.lifting = o->lift && !o->no_planes;
    screen_cursor_picture(&d.screen, cursor_arrow(), CURSOR_TIP, CURSOR_TIP);
    fprintf(stderr, "displayd: the cursor on %s\n", d.screen.cursor_plane ? "the display's cursor plane" : "the overlay plane");
    d.wm = (struct wm){.panel_button_at = panel_button};
    d.has_input = input_attach(&d.input);
    d.hid_fd = hid_open();
    fprintf(stderr, "displayd: %s\n", d.hid_fd >= 0 ? "a keyboard and mouse from " HID_DEVICE : "no " HID_DEVICE);
    d.has_input = d.has_input || d.hid_fd >= 0;
    serve_programs();
    d.has_wayland = wls_init(&d.wayland, &d.scene, d.panel_state.font, o->keymap) == 0;
    d.wayland.begin_move = begin_move, d.wayland.move_ctx = NULL;
    fprintf(stderr, "displayd: %s\n", d.has_wayland ? "a Wayland server" : "no Wayland server");
    if (d.has_wayland) {
        bool listening = wls_listen(&d.wayland, RIO_TRANSPORT_DISPLAY_PORT) == 0;
        fprintf(stderr, "displayd: Wayland clients %s /dev/port/" RIO_TRANSPORT_DISPLAY_PORT "\n",
                listening ? "through" : "not through");
    }
    fprintf(stderr, "displayd: %s\n", d.has_input ? "input from " INPUT_DEVICE " or " HID_DEVICE : "no input: the demo moves the cursor");
}

static int bring_up(const struct options *o) {
    if (bring_up_desktop(o) != 0) {
        return -1;
    }
    bring_up_serving(o);
    return 0;
}

/* What came in since the last frame: input, programs' requests, Wayland
 * clients' requests; the demo stepped and the panel kept up. */
/* Notes how long a part of the frame took since `*from`, and moves `*from`
 * on: the worst of each is what a hitch is made of. */
static void part_took(enum frame_part part, double *from) {
    double t = now();
    d.stats.worst[part] = t - *from > d.stats.worst[part] ? t - *from : d.stats.worst[part];
    *from = t;
}

/* ── the once-a-second look, on a thread of its own ───────────────────────── */

/* What the look found. **The frame's thread opens no file**: a `stat` or a
 * `/proc` read waits for the filesystem or the kernel, and behind a browser
 * that writes all the time such a look took 50 ms, three frames in which the
 * pointer stood still (2026-12-26). A thread of the ordinary class reads,
 * and the frame's thread takes the last reading in a copy. */
struct looked {
    enum desktop_leaving leaving;
    bool settings_there;
    time_t settings_changed, zone_changed;
    off_t settings_size;
    struct panel_meter meter[PANEL_METERS];
    bool net_up, sound_on;
    char net_text[PANEL_STATUS_TEXT], sound_text[PANEL_STATUS_TEXT];
    bool bt_there, bt_on;
    char bt_text[PANEL_STATUS_TEXT];
    bool wifi_there, wifi_on;
    struct wifistat wifi;
    char wifi_text[PANEL_STATUS_TEXT];
    struct btstatus bt;
    char blank[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME]; /* the disks that are not formatted */
    uint32_t blanks;
    struct launch_volume volume[LAUNCH_VOLUMES]; /* the mounted volumes of disks that may be pulled out */
    uint32_t volumes;
    struct launch_file file[LAUNCH_FILES]; /* what is in the desktop's folder */
    uint32_t files;
    struct launch_shortcut shortcut[LAUNCH_SHORTCUTS]; /* the shortcuts of the Menu's folder */
    uint32_t shortcuts;
    bool pulled_said;                /* the kernel's line about disks pulled out in use was there */
    uint32_t pulled;                 /* its count */
    char pulled_model[LAUNCH_MODEL]; /* and the last such disk */
};

/* **No lock between the two threads.** The looking thread is of the
 * ordinary class and may lose its processor at any moment; a mutex it held
 * then kept the frame's thread waiting for as long as a browser kept the
 * processors (41 ms, once in a minute: priority inversion). `made` is odd
 * while `latest` is written, and the frame's thread takes a copy only when
 * it read the same even count before and after: otherwise next frame. */
static struct {
    _Atomic uint64_t made;
    struct looked latest;
} look;

/* The kernel's list of disks read for the ones nothing can be read from:
 * each gets an icon on the desktop that opens the formatter (plan K10.7). */
static void look_at_the_disks(struct looked *l) {
    static char text[4096];
    FILE *f = fopen("/proc/disks", "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    l->blanks = launch_unformatted(text, l->blank);
    memset(l->volume, 0, sizeof l->volume);
    l->volumes = launch_removable(text, l->volume);
    f = fopen("/proc/diskctl", "r");
    n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    l->pulled_said = launch_pulled(text, &l->pulled, l->pulled_model);
}

static int by_file_name(const void *a, const void *b) {
    return strcmp(((const struct launch_file *)a)->name, ((const struct launch_file *)b)->name);
}

/* The desktop's folder read: its entries by name (hidden ones left out),
 * what each is and when it was changed. */
static void look_at_the_desktop_folder(struct looked *l) {
    DIR *dir = opendir(LAUNCH_DESKTOP_DIR);
    const struct dirent *e;
    struct stat st;
    memset(l->file, 0, sizeof l->file);
    l->files = 0;
    while (dir != NULL && l->files < LAUNCH_FILES && (e = readdir(dir)) != NULL) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= LAUNCH_FILE_NAME || fstatat(dirfd(dir), e->d_name, &st, 0) != 0) {
            continue;
        }
        snprintf(l->file[l->files].name, LAUNCH_FILE_NAME, "%s", e->d_name);
        l->file[l->files].dir = S_ISDIR(st.st_mode);
        if (!S_ISDIR(st.st_mode) && shortcut_is(e->d_name)) {
            char path[sizeof LAUNCH_DESKTOP_DIR + LAUNCH_FILE_NAME + 2u];
            snprintf(path, sizeof path, "%s/%s", LAUNCH_DESKTOP_DIR, e->d_name);
            (void)shortcut_read(path, &l->file[l->files].s); /* no target: it stays a file */
        }
        l->file[l->files++].modified = (long long)st.st_mtime;
    }
    if (dir != NULL) {
        closedir(dir);
    }
    qsort(l->file, l->files, sizeof l->file[0], by_file_name);
}

static int by_folder_and_name(const void *a, const void *b) {
    const struct launch_shortcut *x = a, *y = b;
    int first = strcasecmp(x->folder, y->folder);
    return first != 0 ? first : strcasecmp(x->s.name, y->s.name);
}

/* The shortcut files of folder `path` taken as the ones of the Menu's
 * folder `folder` ("" for the Menu's own), while there is room. Ones that
 * cannot be read or name no program are passed over. */
static void look_at_the_shortcuts_in(struct looked *l, const char *path, const char *folder) {
    DIR *dir = opendir(path);
    const struct dirent *e;
    char file[320];
    while (dir != NULL && l->shortcuts < LAUNCH_SHORTCUTS && (e = readdir(dir)) != NULL) {
        struct launch_shortcut *s = &l->shortcut[l->shortcuts];
        if (e->d_name[0] == '.' || !shortcut_is(e->d_name) || snprintf(file, sizeof file, "%s/%s", path, e->d_name) >= (int)sizeof file) {
            continue;
        }
        memset(s, 0, sizeof *s);
        if (shortcut_read(file, &s->s) == 0) {
            snprintf(s->folder, sizeof s->folder, "%.*s", (int)sizeof s->folder - 1, folder);
            l->shortcuts++;
        }
    }
    if (dir != NULL) {
        closedir(dir);
    }
}

/* The Menu's folder read (Matt, 2026-12-30): its shortcuts, and those of
 * each folder in it, in the order of their folders' and their own names. */
static void look_at_the_menu_folder(struct looked *l) {
    DIR *dir = opendir(LAUNCH_MENU_DIR);
    const struct dirent *e;
    struct stat st;
    char path[sizeof LAUNCH_MENU_DIR + LAUNCH_FOLDER_NAME + 2u];
    memset(l->shortcut, 0, sizeof l->shortcut);
    l->shortcuts = 0;
    look_at_the_shortcuts_in(l, LAUNCH_MENU_DIR, "");
    while (dir != NULL && (e = readdir(dir)) != NULL) {
        if (e->d_name[0] != '.' && strlen(e->d_name) < LAUNCH_FOLDER_NAME && fstatat(dirfd(dir), e->d_name, &st, 0) == 0 &&
            S_ISDIR(st.st_mode)) {
            snprintf(path, sizeof path, "%s/%s", LAUNCH_MENU_DIR, e->d_name);
            look_at_the_shortcuts_in(l, path, e->d_name);
        }
    }
    if (dir != NULL) {
        closedir(dir);
    }
    memset(&l->shortcut[l->shortcuts], 0, (LAUNCH_SHORTCUTS - l->shortcuts) * sizeof l->shortcut[0]);
    qsort(l->shortcut, l->shortcuts, sizeof l->shortcut[0], by_folder_and_name);
}

/* The icons' places, when the frame's thread left some to keep, written to
 * their file by this thread (the frame's opens no file). */
static pthread_mutex_t places_lock = PTHREAD_MUTEX_INITIALIZER;
static char places_text[8192];
static bool places_to_write;

static void write_the_places(void) {
    static char text[sizeof places_text];
    bool write_them;
    FILE *f;
    pthread_mutex_lock(&places_lock);
    write_them = places_to_write;
    places_to_write = false;
    memcpy(text, places_text, sizeof text);
    pthread_mutex_unlock(&places_lock);
    f = write_them ? fopen(DESKTOP_PLACES_PATH ".new", "w") : NULL;
    if (f != NULL) {
        bool ok = fputs(text, f) >= 0;
        ok = fclose(f) == 0 && ok;
        if (ok) {
            (void)rename(DESKTOP_PLACES_PATH ".new", DESKTOP_PLACES_PATH);
        }
    }
}

static void look_at_the_files(struct looked *l) {
    struct stat st = {0};
    l->leaving = leaving_now();
    l->settings_there = stat(DESKTOP_SETTINGS_PATH, &st) == 0;
    l->settings_changed = l->settings_there ? st.st_mtime : 0;
    l->settings_size = l->settings_there ? st.st_size : 0;
    l->zone_changed = stat("/etc/localtime", &st) == 0 ? st.st_mtime : 0;
    look_at_the_disks(l);
    look_at_the_desktop_folder(l);
    look_at_the_menu_folder(l);
    write_the_places();
}

/* A live theme's picture for the step the clock is at, made when the theme
 * or the step is not the one last made, and left for the frame's thread.
 * One the frame's thread did not take is dropped for the newer. */
static void a_picture_for_this_step(void) {
    static int made_theme = THEME_NONE;
    static uint32_t made_step = UINT32_MAX;
    int theme = atomic_load(&wanted_theme);
    uint32_t minute = minute_of_the_day();
    if (theme == THEME_NONE || (theme == made_theme && minute / THEME_STEP_MINUTES == made_step)) {
        made_theme = theme == THEME_NONE ? THEME_NONE : made_theme;
        return;
    }
    made_theme = theme, made_step = minute / THEME_STEP_MINUTES;
    drop_theme_picture(atomic_exchange(&picture_made, make_theme_picture((enum theme)theme, minute, d.back.width,
                                                                         d.back.height)));
}

/* The looking thread: started once at the desktop's start, it runs for as
 * long as displayd does and is never joined (the process ends under it). Its
 * meters and panel state are its own; only `look` is shared. */
static void *keep_looking(void *unused) {
    static struct sysmeter meters;
    static struct panel_state shadow;
    struct looked l;
    (void)unused;
    sysmeter_init(&meters, &shadow);
    start_the_test_mirror();
    for (;;) {
        sysmeter_sample(&meters, &shadow, now());
        mirror_what_is_shown();
        look_at_the_beam();
        look_at_the_files(&l);
        a_picture_for_this_step();
        memcpy(l.meter, shadow.meter, sizeof l.meter);
        l.net_up = shadow.net_up, l.sound_on = shadow.sound_on;
        memcpy(l.net_text, shadow.net_text, sizeof l.net_text);
        memcpy(l.sound_text, shadow.sound_text, sizeof l.sound_text);
        l.bt_there = shadow.bt_there, l.bt_on = shadow.bt_on, l.bt = shadow.bt;
        memcpy(l.bt_text, shadow.bt_text, sizeof l.bt_text);
        l.wifi_there = shadow.wifi_there, l.wifi_on = shadow.wifi_on, l.wifi = shadow.wifi;
        memcpy(l.wifi_text, shadow.wifi_text, sizeof l.wifi_text);
        atomic_fetch_add(&look.made, 1);
        memcpy(&look.latest, &l, sizeof l);
        atomic_fetch_add(&look.made, 1);
        sleep(1);
    }
    return NULL;
}

/* **A program brought from elsewhere keeps its own icon** (Matt, 2026-12-29):
 * its picture is read from where the program itself is installed, so that
 * RIO's tree holds no artwork of theirs. A file that is not there, or not a
 * picture, leaves the mark drawn here. The pictures live as long as displayd. */
static void use_the_programs_own_icons(void) {
    static const struct {
        enum icon icon;
        const char *path;
    } own[] = {{ICON_FIREFOX, "/opt/rio/firefox/browser/chrome/icons/default/default48.png"},
               {ICON_VLC, "/usr/share/icons/hicolor/48x48/apps/vlc.png"}};
    static struct canvas pictures[sizeof own / sizeof own[0]];
    (void)icons_load(ICON_PICTURES_DIR); /* the desktop's own icons, where they are installed */
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) {
        if (picture_load_see_through(own[i].path, &pictures[i]) == 0) {
            icon_use_picture(own[i].icon, &pictures[i]);
        }
    }
}

static void start_looking(void) {
    pthread_t thread;
    if (pthread_create(&thread, NULL, keep_looking, NULL) == 0) {
        (void)pthread_detach(thread);
    } else {
        fprintf(stderr, "displayd: no thread for the once-a-second look: the meters and the settings stand still\n");
    }
}

/* The last look, if there is one the frame's thread has not had: true then. */
static bool a_new_look(struct looked *l) {
    uint64_t made = atomic_load(&look.made);
    if ((made & 1u) != 0 || made == d.looks_taken) {
        return false;
    }
    memcpy(l, &look.latest, sizeof *l);
    if (atomic_load(&look.made) != made) {
        return false; /* written meanwhile: the next frame takes it */
    }
    d.looks_taken = made;
    return true;
}

/* The disks that are not formatted, as a look found them: when they are
 * others than before, their icons are drawn and that part of the desktop
 * shown anew. */
static void take_the_blank_disks(const struct looked *l) {
    char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME];
    bool volumes_changed = launch_take_removable(l->volume, l->volumes), files_changed = launch_take_files(l->file, l->files);
    memcpy(names, l->blank, sizeof names);
    if (launch_take_shortcuts(l->shortcut, l->shortcuts)) {
        close_menu(); /* its rows are others now */
    }
    if (launch_take_unformatted(names, l->blanks) || volumes_changed || files_changed) {
        d.icon = -1; /* the icons are others, and so are their numbers */
        d.grabbed = -1;
        drop_the_ghost();
        icons_changed();
    }
    if (d.places_owed && pthread_mutex_trylock(&places_lock) == 0) { /* held by the looking thread: the next look */
        (void)launch_places_text(places_text, sizeof places_text);
        places_to_write = true;
        d.places_owed = false;
        pthread_mutex_unlock(&places_lock);
    }
}

/* The desktop's icons drawn again as they are now (others, moved, another
 * picked out) and the whole screen shown anew: every window's glass frosts
 * the wallpaper they are part of. */
static void icons_changed(void) {
    close_icon_menu();
    desktop_icon_selected(d.icon);
    desktop_icons_changed(&d.wallpaper, d.panel_state.font);
    scene_damage(&d.scene, (struct canvas_rect){0, 0, d.back.width, d.back.height});
}

/* A disk was pulled out with a volume still mounted since the last look:
 * Disk Utility's warning about it is opened (Matt, 2026-12-29). The first
 * look only learns the count: what happened before this session is not news. */
static void warn_of_a_pulled_disk(const struct looked *l) {
    if (l->pulled_said && d.pulled_known && l->pulled > d.pulled) {
        start(launch_pulled_warning(l->pulled_model));
    }
    if (l->pulled_said) {
        d.pulled = l->pulled, d.pulled_known = true;
    }
}

/* What the Bluetooth service says now, taken into the panel; an open sheet
 * is drawn again when what it shows changed (opened again when its height
 * did), and closed when the controller is gone. */
static void take_bluetooth(const struct looked *l) {
    bool changed = memcmp(&d.panel_state.bt, &l->bt, sizeof l->bt) != 0;
    d.panel_state.bt_there = l->bt_there, d.panel_state.bt_on = l->bt_on, d.panel_state.bt = l->bt;
    memcpy(d.panel_state.bt_text, l->bt_text, sizeof l->bt_text);
    if (d.btsheet != 0 && changed) {
        close_bluetooth();
        if (l->bt_there) {
            open_bluetooth();
        }
    }
}

/* What the Wi-Fi service says now, taken into the panel, as take_bluetooth
 * does. True when its icon has to be drawn again. */
static bool take_wifi(const struct looked *l) {
    bool changed = memcmp(&d.panel_state.wifi, &l->wifi, sizeof l->wifi) != 0;
    bool icon = d.panel_state.wifi_there != l->wifi_there || d.panel_state.wifi_on != l->wifi_on ||
                wifisheet_bars(d.panel_state.wifi.signal) != wifisheet_bars(l->wifi.signal);
    d.panel_state.wifi_there = l->wifi_there, d.panel_state.wifi_on = l->wifi_on, d.panel_state.wifi = l->wifi;
    memcpy(d.panel_state.wifi_text, l->wifi_text, sizeof l->wifi_text);
    if (d.wifisheet != 0 && changed) {
        close_wifi();
        open_wifi();
    }
    return icon;
}

/* What a look found, taken into the desktop: the meters as they are, and the
 * settings, the zone and a farewell only when they changed (their files are
 * then read here: once, when the user changed something). */
static bool take_the_look(const struct looked *l) {
    bool icons_changed = d.panel_state.net_up != l->net_up || d.panel_state.sound_on != l->sound_on ||
                         d.panel_state.bt_there != l->bt_there || d.panel_state.bt_on != l->bt_on;
    icons_changed = take_wifi(l) || icons_changed;
    take_bluetooth(l);
    memcpy(d.panel_state.meter, l->meter, sizeof l->meter);
    d.panel_state.net_up = l->net_up, d.panel_state.sound_on = l->sound_on;
    memcpy(d.panel_state.net_text, l->net_text, sizeof l->net_text);
    memcpy(d.panel_state.sound_text, l->sound_text, sizeof l->sound_text);
    farewell(l->leaving);
    if (l->settings_changed != d.settings_changed || l->settings_size != d.settings_size) { /* no file: both 0, as noted */
        take_settings();
    }
    if (l->zone_changed != d.zone_changed) {
        take_zone();
    }
    put_theme_picture(atomic_exchange(&picture_made, NULL));
    take_the_blank_disks(l);
    warn_of_a_pulled_disk(l);
    return icons_changed;
}

/* The meters moved and nothing else did: their strip alone is drawn and
 * composed, not the whole panel (a second of every frame's time, 14 ms and
 * 15 ms under a load, for a few bars). */
static void update_meters(void) {
    struct canvas_rect strip = desktop_panel_meters_at(&d.panel);
    if (d.scene.panel_said == NULL || !say_the_panel(false)) {
        if (d.scene.panel_said != NULL) { /* said until now and no longer sayable: all of it as pixels */
            draw_the_panel();
            strip = (struct canvas_rect){0, 0, d.panel.width, d.panel.height};
        } else {
            strip = desktop_panel_meters(&d.panel, &d.blurred, d.scene.panel_at, &d.panel_state);
        }
    }
    strip.x += d.scene.panel_at.x, strip.y += d.scene.panel_at.y;
    scene_damage_from(&d.scene, strip, d.scene.panel_under ? -1 : (int32_t)SCENE_WINDOWS_MAX);
}

static void take_what_came(double t, int minute) {
    struct looked l;
    bool meters_moved = false;
    double from = now();
    clients_poll(&d.clients);
    if (d.has_wayland) {
        wls_poll(&d.wayland);
    }
    part_took(PART_PROGRAMS, &from);
    menu_pointed_at(d.wm.x, d.wm.y);
    note_hover();
    show_tip_when_rested();
    notices();
    fullscreen_outlived();
    keys_follow_the_top();
    bool changed = windows_changed() || (d.has_demo && demo_step(&d.demo, &d.scene, t, !d.has_input)) || minute != d.panel_state.minute;
    if (a_new_look(&l)) {
        changed = take_the_look(&l) || changed;
        meters_moved = true;
    }
    part_took(PART_EACH_SECOND, &from);
    if (changed) {
        update_panel();
    } else if (meters_moved) {
        update_meters();
    }
    part_took(PART_PANEL, &from);
}

/* The shape the window under the pointer asked for over its content; the
 * arrow while a window is dragged. */
static void shape_cursor(void) {
    int32_t tip_x = 0, tip_y = 0;
    uint32_t under = wm_window_at(&d.scene, d.wm.x, d.wm.y);
    uint32_t shape = d.wm.dragging == 0 ? clients_pointer_shape(&d.clients, under, d.wm.y) : POINTER_ARROW;
    if (shape != d.pointer_shape) {
        const uint32_t *picture = cursor_picture(shape, &tip_x, &tip_y);
        screen_cursor_picture(&d.screen, picture, tip_x, tip_y);
        d.pointer_shape = shape;
    }
}

/* The cursor where the pointer is, or where the demo's script has it. */
static void place_cursor(double t) {
    if (d.has_input) {
        shape_cursor();
        screen_cursor_at(&d.screen, d.wm.x, d.wm.y);
    } else {
        screen_cursor_at(&d.screen, d.screen.fb.width / 2 + (int32_t)(300.0 * cos(t * 0.5)),
                         d.screen.fb.height / 2 + (int32_t)(180.0 * sin(t * 0.9)));
    }
}

static void count_frame(double busy) {
    if (d.wm.dragging != 0) {
        d.stats.drag_frames++, d.stats.drag_busy += busy;
        d.stats.lifted_frames += d.lifted != 0, d.stats.lifted_busy += d.lifted != 0 ? busy : 0.0;
    }
    d.stats.frames++, d.stats.busy_total += busy;
    d.stats.busy_max = busy > d.stats.busy_max ? busy : d.stats.busy_max;
}

/* The pointer and the keys taken, and the cursor put where the pointer is:
 * **first in the frame**, before anything is drawn. The cursor is a plane
 * of the display's own, moved by a register write; behind the panel's
 * once-a-second redraw and the composing it stood still for two frames
 * under a load (2026-12-26). */
static void input_and_cursor_first(double t) {
    double from = now();
    double began = from;
    if (d.has_input) {
        take_input();
    }
    if (!d.leaving) {
        place_cursor(t);
    }
    part_took(PART_INPUT, &from);
    d.stats.cursor += from - began;
}

/* What changed, composed and shown: by the GPU when it was asked for and is
 * there, and on a processor from the frame it fails at (said once). */
#define STATUS_PATH "/run/displayd.status"

/* How the desktop is composed, said in a file for whoever asks (glinfo: what
 * glxinfo's first lines are elsewhere). Written when it changes, which is
 * once or twice in a run: never a frame's own work. */
#define COMPOSES_BY_FLIPS "on the GPU (the accelerant: Vulkan, into the display's two buffers, shown by page flips)"
#define COMPOSES_BY_COPY "on the GPU (the accelerant: Vulkan, into the back buffer it shares; small plain frames on a processor)"

static void say_how_it_composes(bool on_the_gpu) {
    int said = !on_the_gpu ? 1 : d.gpu.flipping ? 3 : 2;
    FILE *f;
    if (d.status_said == said) {
        return;
    }
    d.status_said = said;
    f = fopen(STATUS_PATH, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "pid: %d\ncomposing: %s\nscreen: %dx%d\nwayland: %s\n", (int)getpid(),
            said == 3 ? COMPOSES_BY_FLIPS : said == 2 ? COMPOSES_BY_COPY : "on a processor (canvas)",
            d.back.width, d.back.height, d.has_wayland ? "yes" : "no");
    fclose(f);
}

static void compose_the_frame(void) {
    int32_t shown = d.gpu_on ? gpu_compose(&d.gpu, &d.scene, show, &d.screen) : -1;
    if (shown < 0 && d.gpu_on) {
        fprintf(stderr, "displayd: the GPU's frame failed; composing on a processor from here\n");
        d.gpu_on = false;
        scene_patches_only(&d.scene, false); /* scene_compose wants its glass whole */
    }
    say_how_it_composes(d.gpu_on);
    if (shown < 0) {
        scene_set_fonts(&d.scene, gpu_fonts(&d.gpu), CANVAS_FONTS);
        (void)scene_paint_said(&d.scene); /* a processor reads pixels: they are made first */
    }
    d.stats.rects += shown >= 0 ? (uint32_t)shown : scene_compose(&d.scene, show, &d.screen);
}

/* One frame at time t: the cursor where the pointer is, what came in taken,
 * what changed composed and shown. */
static void frame(double t, int minute) {
    double from = now(), mark;
    input_and_cursor_first(t);
    take_what_came(t, minute);
    if (d.leaving) {
        farewell_step(t); /* nothing else is composed over it */
        return;
    }
    mark = now();
    d.stats.demo += mark - from;
    compose_the_frame();
    part_took(PART_COMPOSING, &mark);
    key_shown();
    if (d.lifted == 0) {
        screen_lift_drop(&d.screen); /* a dropped window is composed by now */
    }
    if (d.has_input && d.lifting) {
        follow_the_drag();
    }
    count_frame(now() - from);
}

/* Sleeps until the frame's time on the monotonic clock; a frame already late
 * is counted, not slept for. */
static void wait_until(double when) {
    struct timespec ts;
    if (when <= now()) {
        d.stats.slow++;
        return;
    }
    ts.tv_sec = (time_t)when, ts.tv_nsec = (long)((when - (double)ts.tv_sec) * 1e9);
    (void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
}

static void report(double took) {
    if (d.gpu_on) {
        gpu_report(&d.gpu);
        gpu_report_windows(&d.gpu, &d.scene);
    }
    printf("displayd: %llu frames in %.1f s (%.1f a second), %llu late; composing took %.2f ms a frame on average, "
           "%.2f ms at most; %llu rectangles\n",
           (unsigned long long)d.stats.frames, took, (double)d.stats.frames / took, (unsigned long long)d.stats.slow,
           d.stats.busy_total * 1e3 / (double)(d.stats.frames ? d.stats.frames : 1), d.stats.busy_max * 1e3,
           (unsigned long long)d.stats.rects);
    printf("displayd: dragging: %llu frames, %.2f ms a frame; on the overlay plane: %llu frames, %.2f ms a frame\n",
           (unsigned long long)d.stats.drag_frames, d.stats.drag_busy * 1e3 / (double)(d.stats.drag_frames ? d.stats.drag_frames : 1),
           (unsigned long long)d.stats.lifted_frames,
           d.stats.lifted_busy * 1e3 / (double)(d.stats.lifted_frames ? d.stats.lifted_frames : 1));
    printf("displayd: a frame's time: demo %.2f ms, cursor %.2f ms, glass %.2f ms, composing %.2f ms, showing %.2f ms; "
           "%.0f pixels composed\n",
           d.stats.demo * 1e3 / (double)d.stats.frames, d.stats.cursor * 1e3 / (double)d.stats.frames,
           d.scene.spent_glass * 1e3 / (double)d.stats.frames, d.scene.spent_compose * 1e3 / (double)d.stats.frames,
           d.scene.spent_show * 1e3 / (double)d.stats.frames, (double)d.scene.pixels / (double)d.stats.frames);
    for (uint32_t i = 0; i < 5u; i++) {
        printf("displayd: the longest %s took: %.2f ms\n", part_names[i], d.stats.worst[i] * 1e3);
    }
    printf("displayd: rectangles that waited for the beam before they were copied to the screen: %llu, %.2f ms each\n",
           (unsigned long long)beam_waits, beam_waits != 0 ? (double)beam_waited_us / 1e3 / (double)beam_waits : 0.0);
    beam_waits = 0, beam_waited_us = 0;
    printf("displayd: a key to its window's next picture: %llu keys, %.2f ms on average, %.2f ms at most\n",
           (unsigned long long)d.stats.keys, d.stats.key_total * 1e3 / (double)(d.stats.keys ? d.stats.keys : 1),
           d.stats.key_worst * 1e3);
}

#ifndef SCHED_RESET_ON_FORK
#define SCHED_RESET_ON_FORK 0x40000000
#endif

/* The desktop's own work goes ahead of every program's: the pointer moves
 * and a window answers a click while a browser keeps all four processors
 * busy (plan K4.2). Round-robin at 20, and what displayd starts is not given
 * the class. Asked of the kernel directly: musl's sched_setscheduler answers
 * ENOSYS without asking. Refused (not root, a test on Linux), it runs as it did. */
static void run_ahead_of_programs(void) {
    int priority = 20;
    (void)syscall(SYS_sched_setscheduler, 0, 2 /* SCHED_RR */ | SCHED_RESET_ON_FORK, &priority);
}

static volatile sig_atomic_t figures_asked;

static volatile sig_atomic_t said_lists_toggled;

static void toggle_said_lists(int signal_number) {
    (void)signal_number;
    said_lists_toggled = 1;
}

/* `kill -USR2 <displayd>`: windows that said their content are drawn from
 * their pixels instead of their lists, or from the lists again: one window,
 * one place, both pictures (plan E2.17's judge on the running desktop). */
static void said_lists_if_toggled(void) {
    static bool off;
    if (said_lists_toggled == 0) {
        return;
    }
    said_lists_toggled = 0;
    off = !off;
    gpu_said_lists(&d.gpu, !off);
    scene_damage(&d.scene, (struct canvas_rect){0, 0, d.back.width, d.back.height});
    printf("displayd: windows that said their content are drawn from their %s\n", off ? "pixels" : "lists");
    (void)fflush(stdout);
}

static volatile sig_atomic_t windows_asked;

static void ask_for_windows(int signal_number) {
    (void)signal_number;
    windows_asked = 1;
}

/* `kill -WINCH <displayd>`: the screenshot tool is about to read the screen.
 * What is shown is copied into /dev/fb0 now (with flips that mirror is
 * otherwise up to a second old), then the programs' windows that can be
 * seen are written to SHOT_WINDOWS_PATH (shotkeys.h), for the tool to offer
 * one to pick: the list appearing tells the tool the screen is fresh.
 * Written beside the name and moved in, so a reader never sees half a list. */
static void windows_if_asked(void) {
    static char list[SCENE_WINDOWS_MAX * 48u];
    FILE *f;
    if (windows_asked == 0) {
        return;
    }
    windows_asked = 0;
    mirror_what_is_shown();
    (void)shotkeys_list_windows(&d.scene, list, sizeof list);
    f = fopen(SHOT_WINDOWS_PATH ".new", "w");
    if (f == NULL) {
        return;
    }
    (void)fputs(list, f);
    if (fclose(f) == 0) {
        (void)rename(SHOT_WINDOWS_PATH ".new", SHOT_WINDOWS_PATH);
    }
}

static void ask_for_figures(int signal_number) {
    (void)signal_number;
    figures_asked = 1;
}

/* `kill -USR1 <displayd>`: the frames' figures since they were last asked for
 * go to the log, and the count starts again. How a stretch is measured while
 * the desktop runs (a browser playing a film): two signals, one at each end.
 * `late` is the frames that began after their time: each is a frame's worth
 * of delay between a key or the mouse and the picture. */
static void figures_if_asked(double *since) {
    if (figures_asked == 0) {
        return;
    }
    figures_asked = 0;
    report(now() - *since);
    (void)fflush(stdout);
    d.stats = (struct stats){0};
    d.scene.spent_glass = d.scene.spent_compose = d.scene.spent_show = 0.0;
    d.scene.pixels = 0;
    *since = now();
}

int main(int argc, char **argv) {
    struct options o;
    double start, next, since;
    if (parse(argc, argv, &o) != 0) {
        usage();
        return 2;
    }
    if (bring_up(&o) != 0) {
        fprintf(stderr, "displayd: the desktop did not come up\n");
        return 1;
    }
    run_ahead_of_programs();
    fade_in();
    (void)signal(SIGUSR1, ask_for_figures);
    (void)signal(SIGUSR2, toggle_said_lists);
    (void)signal(SIGWINCH, ask_for_windows);
    start = next = since = now();
    while (o.seconds == 0.0 || now() - start < o.seconds) {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        frame(now() - start, tm.tm_min);
        next += 1.0 / o.rate;
        wait_until(next);
        figures_if_asked(&since);
        windows_if_asked();
        said_lists_if_toggled();
    }
    report(now() - start);
    if (d.has_wayland) {
        wls_destroy(&d.wayland);
    }
    client_areas_unmap(&d.areas);
    screen_close(&d.screen);
    return 0;
}
