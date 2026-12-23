#include "launch.h"

#include <stddef.h>
#include <string.h>

#define INK 0xff1d2633u
#define ICON_X 70 /* the icons' centre line, as desktop_icons draws them */

static const struct launch_entry desktop[] = {
    {ICON_DRIVE, "ROOT", {"/usr/bin/rio-files", "/", NULL}},
    {ICON_DRIVE, "BOOT", {"/usr/bin/rio-files", "/boot", NULL}},
    {ICON_DISKS, "Disks", {"/usr/bin/rio-files", "/volumes", NULL}},
    {ICON_HOME, "Home", {"/usr/bin/rio-files", "/root", NULL}},
    {ICON_TRASH, "Trash", {NULL}},
};

static const struct launch_entry menu[] = {
    {ICON_TERMINAL, "Terminal", {"/usr/bin/rio-terminal", NULL}},
    {ICON_TRACKER, "Files", {"/usr/bin/rio-files", "/root", NULL}},
    {ICON_PREFERENCES, "Preferences", {"/usr/bin/rio-preferences", NULL}},
    {ICON_APP, "GTK Demo", {"/usr/bin/gtk3-demo", NULL}},
    {ICON_APP, "GTK Widget Factory", {"/usr/bin/gtk3-widget-factory", NULL}},
};

const struct launch_entry *launch_desktop(uint32_t *count) {
    *count = sizeof desktop / sizeof desktop[0];
    return desktop;
}

const struct launch_entry *launch_menu(uint32_t *count) {
    *count = sizeof menu / sizeof menu[0];
    return menu;
}

enum icon launch_icon_for(const char *title) {
    for (size_t i = 0; title != NULL && i < sizeof menu / sizeof menu[0]; i++) {
        size_t n = strlen(menu[i].label);
        if (menu[i].icon != ICON_APP && strncmp(title, menu[i].label, n) == 0) {
            return menu[i].icon;
        }
    }
    return ICON_APP;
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

struct canvas_rect launch_menu_place(struct canvas_rect panel_at, int32_t screen_height, uint32_t rows) {
    int32_t h = (int32_t)rows * MENU_ROW + 2 * MENU_PAD, y = panel_at.y + 236;
    y = y + h > screen_height - 8 ? screen_height - 8 - h : y;
    return (struct canvas_rect){panel_at.x - MENU_WIDTH - 10, y < 8 ? 8 : y, MENU_WIDTH, h};
}

int32_t launch_menu_row_at(uint32_t rows, int32_t x, int32_t y) {
    int32_t row = y >= MENU_PAD ? (y - MENU_PAD) / MENU_ROW : -1;
    return x >= 0 && x < MENU_WIDTH && row >= 0 && row < (int32_t)rows ? row : -1;
}

void launch_menu_draw(struct canvas *surface, const struct canvas_font *font, const struct launch_entry *e,
                      uint32_t rows, int32_t lit) {
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, canvas_rgba(255, 255, 255, 215));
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
}
