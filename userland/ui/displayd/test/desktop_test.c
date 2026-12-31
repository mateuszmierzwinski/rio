/* The desktop (desktop.h, icons.h): the panel's place and rows, the icons. */
#include "desktop.h"
#include "wallpaper.h"
#include "launch.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "icons.h"

/* The panel is a tab in the screen's top right corner, against both edges,
 * as tall as its rows ask and never taller than the screen. */
static void test_the_panel_is_a_tab_in_the_top_right_corner(void) {
    struct canvas_rect big = desktop_panel_at(1920, 1080), small = desktop_panel_at(1280, 720);
    CHECK(big.w == 200 && big.x + big.w == 1920 && big.y == 0 && big.h == 1080);
    CHECK(small.w == 154 && small.x + small.w == 1280 && small.y == 0);
    CHECK(desktop_panel_height(0, 720) == 190 && desktop_panel_height(1, 720) == 225 && desktop_panel_height(3, 720) == 295);
    CHECK(desktop_panel_height(PANEL_TASKS_MAX, 720) == 610 && desktop_panel_height(99, 720) == 610);
    CHECK(desktop_panel_height(PANEL_TASKS_MAX, 480) == 480); /* a small screen: no taller than it */
}

static void test_a_row_names_its_window(void) {
    struct panel_state st;
    struct canvas_rect at = desktop_panel_at(1920, 1080);
    memset(&st, 0, sizeof st);
    st.tasks = 2;
    st.task[0] = (struct panel_task){.window = 7, .icon = ICON_MEDIA, .name = "Media"};
    st.task[1] = (struct panel_task){.window = 9, .icon = ICON_TERMINAL, .name = "Terminal"};
    CHECK(desktop_panel_window_at(at, &st, at.x + 50, at.y + 160) == 7);
    CHECK(desktop_panel_window_at(at, &st, at.x + 50, at.y + 195) == 9);
    CHECK(desktop_panel_window_at(at, &st, at.x + 50, at.y + 230) == 0); /* below the last row */
    CHECK(desktop_panel_window_at(at, &st, at.x + 50, at.y + 60) == 0);  /* the clock */
    CHECK(desktop_panel_window_at(at, &st, at.x - 5, at.y + 160) == 0);  /* off the panel */
    CHECK(desktop_panel_close_at(at, &st, at.x + at.w - 14, at.y + 160) == 7); /* the plate's close mark */
    CHECK(desktop_panel_close_at(at, &st, at.x + 50, at.y + 160) == 0);        /* the plate itself: raises */
    CHECK(desktop_panel_close_at(at, &st, at.x + at.w - 14, at.y + 60) == 0);  /* no plate there */
}

static uint32_t px[64 * 64];

/* Every icon draws inside its square and nowhere else; none draws nothing. */
static void test_icons_stay_in_their_square(void) {
    struct canvas c = {px, 64, 64, 64};
    for (int i = ICON_FOLDER; i < ICON_COUNT; i++) {
        uint32_t inside = 0, outside = 0;
        memset(px, 0, sizeof px);
        icon_draw(&c, (enum icon)i, 16, 16, 32);
        for (int32_t y = 0; y < 64; y++) {
            for (int32_t x = 0; x < 64; x++) {
                bool in = x >= 15 && x < 49 && y >= 15 && y < 49; /* a pixel of anti-aliasing allowed */
                inside += in && px[y * 64 + x] != 0 ? 1u : 0u;
                outside += !in && px[y * 64 + x] != 0 ? 1u : 0u;
            }
        }
        CHECK(inside > 100u && outside == 0u);
    }
    memset(px, 0, sizeof px);
    icon_draw(&c, ICON_NONE, 0, 0, 64);
    icon_draw(&c, ICON_COUNT, 0, 0, 64);
    icon_draw(&c, ICON_FOLDER, 0, 0, 0);
    CHECK(px[32 * 64 + 32] == 0);
    { /* a program's own picture takes the drawn mark's place, in the same square, until it is taken away */
        static uint32_t own[8 * 8];
        const struct canvas picture = {own, 8, 8, 8};
        for (int i = 0; i < 64; i++) {
            own[i] = 0xff2040c0u;
        }
        icon_use_picture(ICON_VLC, &picture);
        icon_draw(&c, ICON_VLC, 16, 16, 32);
        CHECK(px[32 * 64 + 32] == 0xff2040c0u && px[10 * 64 + 10] == 0 && px[50 * 64 + 50] == 0);
        icon_use_picture(ICON_VLC, NULL);
        icon_use_picture(ICON_COUNT, &picture);
        memset(px, 0, sizeof px);
        icon_draw(&c, ICON_VLC, 16, 16, 32);
        CHECK(px[32 * 64 + 32] != 0xff2040c0u);
    }
}

/* The panel drawn without a font: the active row is lighter than the others. */
static void test_the_panel_draws(void) {
    struct canvas_rect at = desktop_panel_at(1920, 1080);
    struct canvas blurred = {calloc(1920u * 1080u, 4), 1920, 1080, 1920};
    struct canvas panel = {calloc((size_t)at.w * (size_t)at.h, 4), at.w, at.h, at.w};
    struct panel_state st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 1920 * 1080; i++) {
        blurred.px[i] = 0xff8090a0u;
    }
    st.tasks = 2, st.active = 1;
    st.task[0] = (struct panel_task){.window = 1, .icon = ICON_NONE, .name = "a"};
    st.task[1] = (struct panel_task){.window = 2, .icon = ICON_NONE, .name = "b"};
    desktop_panel(&panel, &blurred, at, &st);
    CHECK((panel.px[(at.h - 1) * at.w] >> 24) == 0 && (panel.px[at.h / 2 * at.w + at.w / 2] >> 24) == 0xffu); /* the bottom left corner is rounded */
    CHECK((panel.px[0] >> 24) == 0xffu && (panel.px[at.w - 1] >> 24) == 0xffu && (panel.px[at.h * at.w - 1] >> 24) == 0xffu); /* the others are the screen's */
    CHECK((panel.px[(150 + 35 + 16) * at.w + 150] & 0xffu) > (panel.px[(150 + 16) * at.w + 150] & 0xffu));
    free(blurred.px), free(panel.px);
}

static void test_tasks_are_added_and_the_top_one_lit(void) {
    struct panel_state st;
    memset(&st, 0, sizeof st);
    st.active = PANEL_TASKS_MAX;
    panel_add_task(&st, 3, ICON_APP, "a", NULL, PANEL_MARK_DOT, 5);
    panel_add_task(&st, 5, ICON_APP, "b", "note", PANEL_MARK_NONE, 5);
    CHECK(st.tasks == 2 && st.active == 1 && st.task[1].window == 5 && st.task[1].note != NULL);
    for (int i = 0; i < 20; i++) {
        panel_add_task(&st, 100u + (uint32_t)i, ICON_APP, "x", NULL, 0, 0);
    }
    CHECK(st.tasks == PANEL_TASKS_MAX && st.active == 1); /* full: no more, the lit one kept */
    panel_add_task(&st, 0, ICON_APP, "none", NULL, 0, 0);
    CHECK(st.tasks == PANEL_TASKS_MAX);
}

/* A stick with nothing readable on it, a card with one volume that can be read, and the system's
 * drive: only the stick gets an icon, and it opens the formatter. */
static void test_a_disk_that_is_not_formatted_gets_an_icon(void) {
    static const char DISKS[] = "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
                                "part nvme0n1p1 nvme0n1 2048 1048576 unknown - - -\n"
                                "disk sda usb 30979129856 512 none removable Memorex USB Flash Drive\n"
                                "part sda sda 0 60506113 unknown - - -\n"
                                "disk mmcblk1 sd 15931539456 512 dos fixed -\n"
                                "part mmcblk1p1 mmcblk1 2048 1000 unknown - - -\n"
                                "part mmcblk1p2 mmcblk1 4096 31000000 vfat - - PHOTOS\n";
    char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME];
    uint32_t count = 0, fixed = launch_desktop_fixed();
    const struct launch_entry *e = launch_desktop(&count);
    CHECK(count == fixed && fixed != 0);
    CHECK(launch_unformatted(DISKS, names) == 1 && strcmp(names[0], "sda") == 0);
    CHECK(launch_take_unformatted(names, 1));
    CHECK(!launch_take_unformatted(names, 1)); /* the same as before: nothing to draw again */
    e = launch_desktop(&count);
    CHECK(count == fixed + 1 && e[fixed].icon == ICON_BLANK_DISK && strcmp(e[fixed].label, "Unformatted (sda)") == 0);
    CHECK(strcmp(e[fixed].argv[0], "/usr/bin/rio-disks") == 0 && strcmp(e[fixed].argv[2], "sda") == 0);
    CHECK(launch_icon_at(1080, 70, launch_icon_box(1080, fixed).y + 10) == (int32_t)fixed);
    CHECK(launch_unformatted("", names) == 0 && launch_unformatted(NULL, names) == 0);
    CHECK(launch_take_unformatted(names, 0)); /* pulled out: the icon goes */
    (void)launch_desktop(&count);
    CHECK(count == fixed);
}

/* A stick's mounted volumes get icons after the fixed ones; a right click
 * offers Open and Safely remove there, and only Open on the others. */
static void test_a_mounted_stick_gets_an_icon_and_a_menu(void) {
    static const char DISKS[] = "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
                                "part nvme0n1p1 nvme0n1 2048 1048576 vfat mounted,boot,protected /boot BOOT\n"
                                "disk sda usb 30979129856 512 dos removable Memorex USB Flash Drive\n"
                                "part sda1 sda 2048 30251008 vfat mounted /volumes/FATSTICK FATSTICK\n"
                                "part sda2 sda 30253056 30253056 xfs - - DATA\n"
                                "part sda3 sda 60506112 1 xfs mounted /volumes/sda3 -\n";
    struct launch_volume v[LAUNCH_VOLUMES];
    struct launch_entry row[LAUNCH_ICON_MENU];
    uint32_t count = 0, fixed = launch_desktop_fixed();
    const struct launch_entry *e;
    CHECK(launch_removable(DISKS, v) == 3 && strcmp(v[0].disk, "sda") == 0 && strcmp(v[0].label, "FATSTICK") == 0);
    CHECK(strcmp(v[0].at, "/volumes/FATSTICK") == 0 && strcmp(v[2].label, "sda3") == 0); /* no label: its name */
    CHECK(strcmp(v[1].label, "DATA") == 0 && strcmp(v[1].name, "sda2") == 0 && v[1].at[0] == '\0'); /* not mounted: still an icon */
    CHECK(launch_take_removable(v, 3) && !launch_take_removable(v, 3));
    e = launch_desktop(&count);
    CHECK(count == fixed + 3 && strcmp(e[fixed].label, "FATSTICK") == 0 && strcmp(e[fixed].argv[1], "/volumes/FATSTICK") == 0);
    /* The one not mounted is opened through Disk Utility, which mounts it first (Matt, 2026-12-29). */
    CHECK(strcmp(e[fixed + 1].label, "DATA") == 0 && strcmp(e[fixed + 1].argv[0], "/usr/bin/rio-disks") == 0 &&
          strcmp(e[fixed + 1].argv[1], "-open") == 0 && strcmp(e[fixed + 1].argv[2], "sda2") == 0);
    CHECK(launch_icon_menu(fixed, row) == 3 && strcmp(row[0].label, "Open") == 0 && strcmp(row[0].argv[1], "/volumes/FATSTICK") == 0);
    CHECK(strcmp(row[1].label, "Details") == 0 && strcmp(row[1].argv[1], "-details") == 0 && strcmp(row[1].argv[2], "/volumes/FATSTICK") == 0);
    CHECK(strcmp(row[2].label, "Safely remove") == 0 && strcmp(row[2].argv[1], "-eject") == 0 && strcmp(row[2].argv[2], "sda") == 0);
    CHECK(launch_icon_menu(fixed + 1, row) == 2 && strcmp(row[0].label, "Open") == 0 && strcmp(row[1].label, "Safely remove") == 0);
    CHECK(launch_icon_menu(0, row) == 2 && strcmp(row[1].label, "Details") == 0 && strcmp(row[1].argv[2], "/") == 0); /* ROOT: nothing to remove */
    CHECK(launch_icon_menu(4, row) == 0 && launch_icon_menu(99, row) == 0);    /* Trash starts nothing; no such icon */
    CHECK(launch_take_removable(v, 0)); /* ejected or pulled: the icons go */
    (void)launch_desktop(&count);
    CHECK(count == fixed);
}

/* The desktop is a folder: what is in it shows as icons after the disks,
 * each in a cell it keeps; an icon dropped elsewhere goes there; sorting
 * packs the desktop's own behind the disks. */
static void test_the_desktop_folders_files_are_icons_that_move(void) {
    static const struct launch_file files[] = {{.name = "notes.txt", .modified = 300}, {.name = "Photos", .dir = true, .modified = 100}, {.name = "a.c", .modified = 200}};
    struct launch_entry row[LAUNCH_ICON_MENU];
    uint32_t count = 0, fixed = launch_desktop_fixed(), menu = 0, sub = 0;
    const struct launch_entry *e, *m;
    struct canvas_rect first, moved;
    launch_screen(1000, 720); /* eight columns of seven rows, 110 by 93 */
    CHECK(launch_take_files(files, 3) && !launch_take_files(files, 3));
    e = launch_desktop(&count);
    CHECK(count == fixed + 3 && e[fixed].icon == ICON_TEXT && e[fixed + 1].icon == ICON_FOLDER);
    CHECK(strcmp(e[fixed + 1].argv[0], "/usr/bin/rio-files") == 0 && strcmp(e[fixed + 1].argv[1], "/root/Desktop/Photos") == 0);
    CHECK(strcmp(e[fixed].argv[3], "/root/Desktop/notes.txt") == 0); /* a file: the editor on it */
    first = launch_icon_box(720, fixed);
    CHECK(first.y == 40 + 5 * 93 && launch_icon_at(720, first.x + 10, first.y + 10) == (int32_t)fixed);
    CHECK(launch_icon_drop(fixed, 500, 290)); /* dragged to the middle: column 4, row 2 */
    moved = launch_icon_box(720, fixed);
    CHECK(moved.x == first.x + 4 * 110 && moved.y == 40 + 2 * 93 && launch_icon_at(720, 500, 290) == (int32_t)fixed);
    CHECK(!launch_icon_drop(99, 10, 10));
    launch_icons_pack(LAUNCH_SORT_TYPE); /* after the five: folders first, then by ending: Photos, a.c, notes.txt */
    CHECK(launch_icon_box(720, fixed + 1).y == 40 + 5 * 93 && launch_icon_box(720, fixed + 1).x == first.x);
    CHECK(launch_icon_box(720, fixed + 2).y == 40 + 6 * 93 && launch_icon_box(720, fixed).x == first.x + 110);
    launch_icons_pack(LAUNCH_SORT_DATE); /* the newest first: notes.txt */
    CHECK(launch_icon_box(720, fixed).y == 40 + 5 * 93 && launch_icon_box(720, fixed).x == first.x);
    launch_icons_pack(LAUNCH_SORT_NAME); /* a.c, notes.txt, Photos: by the letters, capitals or not */
    CHECK(launch_icon_box(720, fixed + 2).y == 40 + 5 * 93 && launch_icon_box(720, fixed + 1).x == first.x + 110);
    CHECK(launch_icon_menu(fixed, row) == 3 && strcmp(row[1].label, "Copy") == 0 && strcmp(row[1].argv[1], "-copy") == 0);
    CHECK(strcmp(row[2].label, "Details") == 0 && strcmp(row[2].argv[2], "/root/Desktop/notes.txt") == 0);
    m = launch_desktop_menu(&menu);
    CHECK(menu == 6 && strcmp(m[0].label, "New folder") == 0 && strcmp(m[0].argv[3], "/root/Desktop") == 0);
    CHECK(launch_submenu(m[1].argv[0], &sub) != NULL && sub == 2 && launch_submenu(m[4].argv[0], &sub) != NULL && sub == 3);
    CHECK(launch_submenu(m[0].argv[0], &sub) == NULL && strcmp(m[5].argv[1], "desktop") == 0);
    CHECK(launch_take_files(files, 0));
    (void)launch_desktop(&count);
    CHECK(count == fixed);
}

/* A shortcut file on the desktop is its program's icon: its own name and
 * icon, a press starts the target with its arguments, Details is of the file. */
static void test_a_shortcut_on_the_desktop_starts_its_program(void) {
    static struct launch_file files[2] = {{.name = "a.lnk", .modified = 1}, {.name = "b.lnk", .modified = 2}};
    struct launch_entry row[LAUNCH_ICON_MENU];
    uint32_t count = 0, fixed = launch_desktop_fixed();
    const struct launch_entry *e;
    CHECK(shortcut_parse("Name=Song\nTarget=/usr/bin/rio-music\nArguments=-play \"my song.wav\"\nIcon=media\n", "a.lnk", &files[0].s));
    CHECK(shortcut_parse("Name=Song\nTarget=/usr/bin/rio-vlc\n", "b.lnk", &files[1].s)); /* called the same: each keeps its own place */
    CHECK(launch_take_files(files, 2));
    e = launch_desktop(&count);
    CHECK(count == fixed + 2 && e[fixed].icon == ICON_MEDIA && strcmp(e[fixed].label, "Song") == 0);
    CHECK(strcmp(e[fixed].argv[0], "/usr/bin/rio-music") == 0 && strcmp(e[fixed].argv[2], "my song.wav") == 0 && e[fixed].argv[3] == NULL);
    CHECK(e[fixed + 1].icon == ICON_APP && strcmp(e[fixed + 1].argv[0], "/usr/bin/rio-vlc") == 0);
    CHECK(launch_icon_box(720, fixed).y != launch_icon_box(720, fixed + 1).y || launch_icon_box(720, fixed).x != launch_icon_box(720, fixed + 1).x);
    CHECK(launch_icon_menu(fixed, row) == 3 && strcmp(row[2].argv[2], "/root/Desktop/a.lnk") == 0);
    CHECK(launch_take_files(files, 0));
}

static void test_a_pulled_disk_is_read_from_the_kernels_line(void) {
    char model[LAUNCH_MODEL];
    uint32_t n = 99;
    CHECK(launch_pulled("state idle\nlast - -> 0\npulled-in-use 2 Memorex USB Flash Drive\n", &n, model));
    CHECK(n == 2 && strcmp(model, "Memorex USB Flash Drive") == 0);
    CHECK(launch_pulled("pulled-in-use 0 -\n", &n, model) && n == 0);
    CHECK(!launch_pulled("state idle\n", &n, model) && !launch_pulled("", &n, model));
    CHECK(strcmp(launch_pulled_warning("Memorex")->argv[1], "-pulled") == 0);
    CHECK(strcmp(launch_pulled_warning("-")->argv[2], "A disk") == 0);
}

static void test_a_windows_icon_comes_from_its_title(void) {
    CHECK(launch_icon_for("Terminal") == ICON_TERMINAL && launch_icon_for("Files: /etc") == ICON_TRACKER);
    CHECK(launch_icon_for("System Settings") == ICON_PREFERENCES);
    CHECK(launch_icon_for("GTK Demo") == ICON_APP && launch_icon_for("") == ICON_APP && launch_icon_for(NULL) == ICON_APP);
    CHECK(launch_icon_for("terminal") == ICON_APP); /* the name as the Menu writes it */
}

static uint32_t a_pid(uint32_t window) {
    return window == 7 ? 412u : 0u;
}

/* The open windows as the lines the task manager reads. */
static void test_the_windows_are_said_as_lines(void) {
    struct panel_state st = {.tasks = 2, .task = {{.window = 7, .name = "Terminal"}, {.window = 9, .name = "Files: /root"}}};
    char text[64], small[20];
    CHECK(panel_windows_text(&st, a_pid, text, sizeof text) == strlen(text));
    CHECK(strcmp(text, "7 412 Terminal\n9 0 Files: /root\n") == 0);
    CHECK(panel_windows_text(&st, NULL, text, sizeof text) > 0 && strncmp(text, "7 0 Terminal\n", 13) == 0);
    CHECK(panel_windows_text(&st, a_pid, small, sizeof small) == 15); /* the second line does not fit: left out whole */
    CHECK(strcmp(small, "7 412 Terminal\n") == 0);
    st.tasks = 0;
    CHECK(panel_windows_text(&st, a_pid, text, sizeof text) == 0 && text[0] == '\0');
}

/* A press on a meter opens the task manager on that meter's tab. */
static void test_meters_open_the_task_manager(void) {
    struct canvas_rect at = desktop_panel_at(1280, 720), strip;
    struct canvas panel = {.width = at.w, .height = at.h};
    int32_t step = at.w / 4, y;
    strip = desktop_panel_meters_at(&panel);
    y = at.y + strip.y + strip.h / 2;
    CHECK(desktop_panel_meter_at(at, at.x + step / 2, y) == 0);
    CHECK(desktop_panel_meter_at(at, at.x + step + step / 2, y) == 1);
    CHECK(desktop_panel_meter_at(at, at.x + 3 * step + step / 2, y) == 3);
    CHECK(desktop_panel_meter_at(at, at.x + step / 2, at.y + strip.y - 1) == -1);
    CHECK(desktop_panel_meter_at(at, at.x + step / 2, at.y + strip.y + strip.h) == -1);
    CHECK(desktop_panel_meter_at(at, at.x + 2, y) == -1 && desktop_panel_meter_at(at, at.x - 5, y) == -1);
    CHECK(strcmp(launch_task_manager(0)->argv[1], "performance") == 0);
    CHECK(strcmp(launch_task_manager(1)->argv[1], "memory") == 0);
    CHECK(strcmp(launch_task_manager(2)->argv[1], "networking") == 0);
    CHECK(strcmp(launch_task_manager(3)->argv[1], "temperatures") == 0);
    CHECK(launch_task_manager(-1) == NULL && launch_task_manager(4) == NULL);
    CHECK(launch_icon_for("Task Manager") == ICON_MEMORY);
}

/* The status icons at the panel's foot, and where their tips go. */
static void test_status_icons_and_tips(void) {
    struct canvas_rect at = desktop_panel_at(1280, 720), tip;
    int32_t y = at.y + at.h - 16;
    CHECK(desktop_panel_status_at(at, at.x + 16, y) == PANEL_STATUS_NETWORK);
    CHECK(desktop_panel_status_at(at, at.x + 40, y) == PANEL_STATUS_SOUND);
    CHECK(desktop_panel_status_at(at, at.x + 66, y) == PANEL_STATUS_BLUETOOTH);
    CHECK(desktop_panel_status_at(at, at.x + 90, y) == PANEL_STATUS_WIFI);
    CHECK(desktop_panel_status_at(at, at.x + 112, y) == PANEL_STATUS_NONE);
    CHECK(desktop_panel_status_at(at, at.x + 16, y - 60) == PANEL_STATUS_NONE);
    tip = desktop_tip_place(at, PANEL_STATUS_SOUND, 400, 1280); /* wider than the room to the screen's edge */
    CHECK(tip.x + tip.w <= at.x && tip.y >= at.y && tip.y + tip.h <= at.y + at.h && tip.w == 418);
    tip = desktop_tip_place(at, PANEL_STATUS_NETWORK, 5000, 1280);
    CHECK(tip.x == 6); /* wider than the screen: from its left */
    CHECK(desktop_tip_text_width(NULL, "words") == 0);
}

/* The Menu ends with the machine's own entries, and a refused hibernation
 * is told with the kernel's reason. */
static void test_power_entries_and_the_refusal(void) {
    uint32_t n = 0;
    const struct launch_entry *e = launch_power(&n);
    char words[LAUNCH_NOTICE] = "untouched";
    CHECK(n >= 3 && strcmp(e[n - 3].label, "Hibernate") == 0 && e[n - 3].hibernates && e[n - 3].icon == ICON_SLEEP);
    CHECK(strcmp(e[n - 2].label, "Restart") == 0 && strcmp(e[n - 2].argv[0], "/sbin/reboot") == 0 && e[n - 2].argv[1] == NULL);
    CHECK(strcmp(e[n - 1].label, "Shut down") == 0 && strcmp(e[n - 1].argv[1], "-poweroff") == 0 && !e[n - 1].hibernates);
    CHECK(launch_refusal("result: -16\nstate: USB (xHCI) is in use\npages: 0\n", words));
    CHECK(strcmp(words, "Cannot hibernate: USB (xHCI) is in use") == 0);
    strcpy(words, "untouched");
    CHECK(!launch_refusal("result: 0\nstate: never tried\n", words) && strcmp(words, "untouched") == 0);
    CHECK(!launch_refusal("", words) && !launch_refusal("state: x\n", words) && !launch_refusal("result: abc\nstate: x\n", words));
    CHECK(launch_refusal("result: -5\nstate: 0123456789012345678901234567890123456789012345678901234567890123456789 and far more than fits in the line", words));
    CHECK(strlen(words) < LAUNCH_NOTICE);
}

/* A picture fills the screen from its middle, never stretched; and it
 * becomes the wallpaper and its blurred copy at the screen's size. */
static void test_a_picture_as_the_wallpaper(void) {
    struct canvas_rect c = wallpaper_cover(4000, 1000, 1920, 1080); /* far wider: the sides go */
    CHECK(c.h == 1000 && c.w == 1777 && c.x == (4000 - 1777) / 2 && c.y == 0);
    c = wallpaper_cover(1000, 4000, 1920, 1080); /* far higher: top and foot go */
    CHECK(c.w == 1000 && c.h == 562 && c.x == 0 && c.y == (4000 - 562) / 2);
    c = wallpaper_cover(1920, 1080, 1280, 720); /* the same shape: all of it */
    CHECK(c.x == 0 && c.y == 0 && c.w == 1920 && c.h == 1080);
    c = wallpaper_cover(1, 1, 1280, 720);
    CHECK(c.w == 1 && c.h == 1);
    CHECK(wallpaper_cover(0, 10, 1280, 720).w == 0 && wallpaper_cover(10, 10, 0, 720).w == 0 && wallpaper_cover(-5, 10, 100, 100).w == 0);
    {
        static uint32_t pic[40 * 20], wall[64 * 36], blur[64 * 36];
        struct canvas picture = {pic, 40, 20, 40}, wallpaper = {wall, 64, 36, 64}, blurred = {blur, 64, 36, 64};
        for (int i = 0; i < 40 * 20; i++) {
            pic[i] = i % 40 < 20 ? 0xffff0000u : 0xff0000ffu; /* red on the left, blue on the right */
        }
        CHECK(wallpaper_from(&picture, &wallpaper, &blurred) == 0);
        CHECK(wall[18 * 64 + 4] == 0xffff0000u && wall[18 * 64 + 60] == 0xff0000ffu);
        CHECK((blur[18 * 64 + 2] >> 24) == 0xffu && (blur[18 * 64 + 2] & 0x00ff0000u) > (blur[18 * 64 + 62] & 0x00ff0000u));
    }
}

/* The meters' strip drawn again by itself leaves the panel as a whole
 * drawing leaves it: over a wallpaper that is not flat, with the meters at
 * new values, pixel for pixel; and nothing outside the strip is touched. */
static void test_the_meters_strip_is_the_panels(void) {
    struct canvas_rect at = desktop_panel_at(1920, 1080), strip;
    struct canvas blurred = {calloc(1920u * 1080u, 4), 1920, 1080, 1920};
    struct canvas whole = {calloc((size_t)at.w * (size_t)at.h, 4), at.w, at.h, at.w};
    struct canvas part = {calloc((size_t)at.w * (size_t)at.h, 4), at.w, at.h, at.w};
    struct panel_state st;
    uint32_t differ = 0, outside = 0;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 1920 * 1080; i++) {
        blurred.px[i] = 0xff000000u | (uint32_t)(i * 2654435761u >> 8);
    }
    desktop_panel(&part, &blurred, at, &st); /* as it was a second ago */
    for (uint32_t m = 0; m < PANEL_METERS; m++) {
        st.meter[m].bar[PANEL_METER_BARS - 1u] = (uint8_t)(20u + 20u * m);
    }
    desktop_panel(&whole, &blurred, at, &st);
    for (int i = 0; i < at.w * at.h; i++) {
        outside += part.px[i] != whole.px[i] && (i / at.w < 86 || i / at.w >= 140) ? 1u : 0u;
    }
    strip = desktop_panel_meters(&part, &blurred, at, &st);
    for (int i = 0; i < at.w * at.h; i++) {
        differ += part.px[i] != whole.px[i] ? 1u : 0u;
    }
    CHECK(outside == 0); /* the meters change nothing outside their strip */
    CHECK(differ == 0);
    CHECK(strip.x == 0 && strip.w == at.w && strip.y >= 80 && strip.y + strip.h <= 150);
    free(blurred.px), free(whole.px), free(part.px);
}

int main(void) {
    RUN(test_the_meters_strip_is_the_panels);
    RUN(test_a_picture_as_the_wallpaper);
    RUN(test_power_entries_and_the_refusal);
    RUN(test_status_icons_and_tips);
    RUN(test_meters_open_the_task_manager);
    RUN(test_the_windows_are_said_as_lines);
    RUN(test_a_windows_icon_comes_from_its_title);
    RUN(test_a_disk_that_is_not_formatted_gets_an_icon);
    RUN(test_a_mounted_stick_gets_an_icon_and_a_menu);
    RUN(test_the_desktop_folders_files_are_icons_that_move);
    RUN(test_a_shortcut_on_the_desktop_starts_its_program);
    RUN(test_a_pulled_disk_is_read_from_the_kernels_line);
    RUN(test_the_panel_is_a_tab_in_the_top_right_corner);
    RUN(test_a_row_names_its_window);
    RUN(test_icons_stay_in_their_square);
    RUN(test_the_panel_draws);
    RUN(test_tasks_are_added_and_the_top_one_lit);
    return check_failures != 0;
}
