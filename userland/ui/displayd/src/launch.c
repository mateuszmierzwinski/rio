#include "look.h"
#include "launch.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define INK look_ink()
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
    {.icon = ICON_APP, .label = "Firefox", .argv = {"/opt/rio/firefox/rio-firefox", NULL}},
    {.icon = ICON_PREFERENCES, .label = "System Settings", .argv = {"/usr/bin/rio-settings", NULL}},
    {.icon = ICON_APP, .label = "GTK Demo", .argv = {"/usr/bin/gtk3-demo", NULL}},
    {.icon = ICON_APP, .label = "GTK Widget Factory", .argv = {"/usr/bin/gtk3-widget-factory", NULL}},
};

/* What the machine itself does: a row of icons at the Menu's foot, each
 * named when the pointer is on it (Matt, 2026-12-23). */
static const struct launch_entry power[] = {
    {.icon = ICON_SLEEP, .label = "Hibernate", .argv = {"/sbin/hibernate", NULL}, .hibernates = true},
    {.icon = ICON_RESTART, .label = "Restart", .argv = {"/sbin/reboot", NULL}},
    {.icon = ICON_POWER, .label = "Shut down", .argv = {"/sbin/reboot", "-poweroff", NULL}},
};

#define POWER_ROW 58   /* the foot's height: the icons and their names under them */
#define POWER_COUNT 3
#define POWER_CELL (MENU_WIDTH / POWER_COUNT) /* the icons are spread over the menu's width */
#define POWER_ICON 26

/* The mixer: System Settings' volumes alone, in a small window. */
static const struct launch_entry mixer = {.icon = ICON_MEDIA, .label = "Volume", .argv = {"/usr/bin/rio-settings", "mixer", NULL}};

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

enum icon launch_icon_for(const char *title) {
    for (size_t i = 0; title != NULL && i < sizeof menu / sizeof menu[0]; i++) {
        size_t n = strlen(menu[i].label);
        if (menu[i].icon != ICON_APP && strncmp(title, menu[i].label, n) == 0) {
            return menu[i].icon;
        }
    }
    return title != NULL && strcmp(title, mixer.label) == 0 ? mixer.icon : ICON_APP;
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

struct canvas_rect launch_menu_place(struct canvas_rect tab_at, int32_t screen_height, uint32_t rows) {
    int32_t h = MENU_PAD + (int32_t)rows * MENU_ROW + POWER_ROW, y = tab_at.y + tab_at.h + 6; /* the foot ends the menu: no pad under it */
    y = y + h > screen_height - 8 ? screen_height - 8 - h : y;
    return (struct canvas_rect){tab_at.x + 8, y < 8 ? 8 : y, MENU_WIDTH, h};
}

int32_t launch_menu_row_at(uint32_t rows, int32_t x, int32_t y) {
    int32_t row = y >= MENU_PAD ? (y - MENU_PAD) / MENU_ROW : -1;
    return x >= 0 && x < MENU_WIDTH && row >= 0 && row < (int32_t)rows ? row : -1;
}

int32_t launch_menu_power_at(uint32_t rows, int32_t x, int32_t y) {
    int32_t top = MENU_PAD + (int32_t)rows * MENU_ROW, i = x >= 0 ? x / POWER_CELL : -1;
    return y >= top && y < top + POWER_ROW && i >= 0 && i < POWER_COUNT ? i : -1;
}

/* The Menu's foot: the power icons spread over its width, each named under
 * it, the one under the pointer picked out. */
static void draw_power(struct canvas *surface, const struct canvas_font *font, int32_t top, int32_t lit) {
    for (int32_t i = 0; i < POWER_COUNT; i++) {
        int32_t mid = i * POWER_CELL + POWER_CELL / 2;
        if (i == lit) {
            canvas_round_rect(surface, (struct canvas_rect){i * POWER_CELL + 6, top + 2, POWER_CELL - 12, POWER_ROW - 6}, 9,
                              canvas_rgba(47, 127, 208, 60));
        }
        icon_draw(surface, power[i].icon, mid - POWER_ICON / 2, top + 6, POWER_ICON);
        if (font != NULL) {
            int32_t w = canvas_text_width(font, 11.0f, power[i].label);
            canvas_text(surface, font, mid - w / 2, top + 46, 11.0f, power[i].label, INK);
        }
    }
}

void launch_menu_draw(struct canvas *surface, const struct canvas_font *font, const struct launch_entry *e,
                      uint32_t rows, int32_t lit, int32_t power_lit) {
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(215));
    for (uint32_t i = 0; i < rows; i++) {
        int32_t y = MENU_PAD + (int32_t)i * MENU_ROW;
        if ((int32_t)i == lit) {
            canvas_round_rect(surface, (struct canvas_rect){6, y + 2, surface->width - 12, MENU_ROW - 4}, 9,
                              canvas_rgba(47, 127, 208, 60));
        }
        icon_draw(surface, e[i].icon, 14, y + 8, 28);
        if (font != NULL) {
            canvas_text(surface, font, 54, y + 28, 16.0f, e[i].label, INK);
        }
    }
    draw_power(surface, font, MENU_PAD + (int32_t)rows * MENU_ROW, power_lit);
}
