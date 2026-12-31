#include "look.h"
#include "icons.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <strings.h>

#include "effects.h"
#include "picture.h"

/* Where an icon is drawn: its canvas, its corner and the size of one unit of
 * its 32 x 32 grid. */
struct pen {
    struct canvas *c;
    float x, y, u;
};

/* A rounded box on the grid. */
static void box(const struct pen *p, float x, float y, float w, float h, float r, canvas_color color) {
    canvas_round_rect(p->c,
                      (struct canvas_rect){(int32_t)lroundf(p->x + x * p->u), (int32_t)lroundf(p->y + y * p->u),
                                           (int32_t)lroundf(w * p->u), (int32_t)lroundf(h * p->u)},
                      (int32_t)lroundf(r * p->u), color);
}

static void dot(const struct pen *p, float cx, float cy, float r, canvas_color color) {
    box(p, cx - r, cy - r, 2.0f * r, 2.0f * r, r, color);
}

static void tri(const struct pen *p, float x0, float y0, float x1, float y1, float x2, float y2, canvas_color color) {
    const float t[6] = {p->x + x0 * p->u, p->y + y0 * p->u, p->x + x1 * p->u,
                        p->y + y1 * p->u, p->x + x2 * p->u, p->y + y2 * p->u};
    canvas_triangle(p->c, t, color);
}

/* ── the pictures ─────────────────────────────────────────────────────────── */

static void folder_in(const struct pen *p, canvas_color back, canvas_color front) {
    box(p, 2, 6, 12, 6, 2, back);
    box(p, 2, 8, 28, 20, 3, back);
    box(p, 2, 11, 28, 17, 3, front);
    box(p, 3, 11, 26, 1, 0.5f, 0x60606060u /* white, premultiplied */);
}

static void folder(const struct pen *p) {
    folder_in(p, 0xff3d93d6u, 0xff66b8f0u);
}

static void drive(const struct pen *p) {
    box(p, 3, 9, 26, 17, 4, 0xff9aa3aeu);
    box(p, 3, 9, 26, 10, 4, 0xffd9dee5u);
    box(p, 6, 21, 12, 1.5f, 0.7f, 0xff6c7580u);
    dot(p, 25, 22, 1.4f, 0xff4cd964u);
}

static void disks(const struct pen *p) {
    box(p, 5, 6, 22, 10, 3, 0xffc4cad2u);
    drive(p);
}

static void home(const struct pen *p) {
    folder(p);
    tri(p, 16, 12, 9, 19, 23, 19, 0xffffffffu);
    box(p, 11, 18, 10, 7, 1, 0xffffffffu);
    box(p, 14.5f, 20.5f, 3, 4.5f, 0.5f, 0xff3d93d6u);
}

static void trash(const struct pen *p) {
    box(p, 7, 6, 18, 3, 1.5f, 0xff8e979fu);
    box(p, 13, 4, 6, 3, 1.5f, 0xff8e979fu);
    box(p, 8, 10, 16, 19, 3, 0xffd0d6dcu);
    for (int i = 0; i < 3; i++) {
        box(p, 11.0f + 4.0f * (float)i, 13, 1.6f, 13, 0.8f, 0xff9aa3aeu);
    }
}

static void tracker(const struct pen *p) {
    folder(p);
    dot(p, 21, 19, 5.5f, 0xff2a5f8fu);
    dot(p, 21, 19, 3.8f, 0xffe8f3fcu);
    tri(p, 24, 23, 29, 28, 27, 29.5f, 0xff2a5f8fu);
    tri(p, 24, 23, 25.5f, 21.5f, 29, 28, 0xff2a5f8fu);
}

static void media(const struct pen *p) {
    box(p, 3, 3, 26, 26, 6, 0xffe8473fu);
    tri(p, 12, 9, 12, 23, 23, 16, 0xffffffffu);
}

static void terminal(const struct pen *p) {
    box(p, 3, 4, 26, 24, 5, 0xff262b33u);
    tri(p, 8, 10, 8, 13, 13, 13.5f, 0xffe6edf3u);
    tri(p, 8, 17, 8, 14, 13, 13.5f, 0xffe6edf3u);
    box(p, 15, 19, 8, 2, 1, 0xffe6edf3u);
}

/* A cog: eight teeth round a wheel, a hole in its middle. */
static void preferences(const struct pen *p) {
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 0.785398f, ca = cosf(a), sa = sinf(a);
        float ox = 16.0f + 13.5f * ca, oy = 16.0f + 13.5f * sa, sx = -sa * 2.6f, sy = ca * 2.6f;
        tri(p, 16 + sx, 16 + sy, ox + sx, oy + sy, ox - sx, oy - sy, 0xff7d8792u);
        tri(p, 16 + sx, 16 + sy, ox - sx, oy - sy, 16 - sx, 16 - sy, 0xff7d8792u);
    }
    dot(p, 16, 16, 10.5f, 0xff7d8792u);
    dot(p, 16, 16, 7, 0xffaeb6bfu);
    dot(p, 16, 16, 3.5f, 0xffeef1f4u);
}

static void browser(const struct pen *p) {
    dot(p, 16, 16, 13, 0xff2f86e6u);
    dot(p, 11, 12, 5, 0xff4fc26bu);
    dot(p, 21, 21, 4.5f, 0xff4fc26bu);
    dot(p, 22, 9, 3, 0xfff5c842u);
    box(p, 4, 15.3f, 24, 1.4f, 0.7f, 0x70707070u);
}

static void mail(const struct pen *p) {
    box(p, 3, 8, 26, 17, 2.5f, 0xffc9d0d8u);
    box(p, 4, 9, 24, 15, 2, 0xfff7f9fbu);
    tri(p, 4, 9.5f, 28, 9.5f, 16, 18.5f, 0xffc9d0d8u);
    tri(p, 6, 9.5f, 26, 9.5f, 16, 16.8f, 0xfff7f9fbu);
}

static void text(const struct pen *p) {
    box(p, 6, 3, 20, 26, 2, 0xffc5ccd4u);
    box(p, 7, 4, 18, 24, 1.5f, 0xfffdfdfeu);
    for (int i = 0; i < 6; i++) {
        box(p, 10, 8.0f + 3.0f * (float)i, i == 5 ? 7.0f : 12.0f, 1.3f, 0.6f, 0xff9aa6b2u);
    }
    tri(p, 21, 21, 25, 21, 21, 26, 0xff3d93d6u);
}

static void monitor(const struct pen *p) {
    static const float line[] = {5, 18, 10, 18, 12.5f, 12, 15.5f, 23, 18.5f, 9, 21.5f, 18, 27, 18};
    box(p, 3, 4, 26, 24, 5, 0xff1f2a30u);
    for (int i = 0; i + 3 < (int)(sizeof line / sizeof line[0]); i += 2) {
        float x0 = line[i], y0 = line[i + 1], x1 = line[i + 2], y1 = line[i + 3];
        tri(p, x0, y0 - 0.8f, x1, y1 - 0.8f, x1, y1 + 0.8f, 0xff38d98au);
        tri(p, x0, y0 - 0.8f, x1, y1 + 0.8f, x0, y0 + 0.8f, 0xff38d98au);
    }
}

static void calendar(const struct pen *p) {
    box(p, 4, 5, 24, 23, 3, 0xffe1e5eau);
    box(p, 5, 6, 22, 21, 2.5f, 0xffffffffu);
    box(p, 4, 5, 24, 7, 3, 0xffe5534bu);
    for (int i = 0; i < 9; i++) {
        box(p, 8.0f + 6.0f * (float)(i % 3), 15.0f + 4.0f * (float)(i / 3), 3, 2, 0.6f,
            i == 4 ? 0xffe5534bu : 0xffb6bec7u);
    }
}

static void app(const struct pen *p) {
    box(p, 4, 4, 24, 24, 6, 0xff8a7cf0u);
    box(p, 10, 10, 12, 12, 3, 0xd0d0d0d0u);
}

typedef void (*icon_painter)(const struct pen *p);

/* Indexed by enum icon (ICON_NONE draws nothing). */
#define FLAT (look_dark() ? 0xffd5dde8u : 0xff3a4552u) /* the flat marks' one colour, no tile: dark grey, light on dark glass */
#define ARC_STEPS 40

/* An arc drawn as a string of discs about (cx, cy): from `from` to `to`
 * degrees (0 at the top, clockwise), `thick` wide at its middle and `tip`
 * wide at its ends. Flat marks are made of these: a mark with a hole cut in
 * it would need to know what is behind it. */
static void arc(const struct pen *p, float cx, float cy, float radius, float from, float to, float thick, float tip) {
    for (int i = 0; i <= ARC_STEPS; i++) {
        float t = (float)i / (float)ARC_STEPS, a = (from + (to - from) * t) * 3.14159265f / 180.0f;
        float middle = 1.0f - fabsf(2.0f * t - 1.0f); /* 0 at the ends, 1 half way */
        dot(p, cx + radius * sinf(a), cy - radius * cosf(a), (tip + (thick - tip) * middle) / 2.0f, FLAT);
    }
}

/* Hibernate: a crescent moon. */
static void sleep_mark(const struct pen *p) {
    arc(p, 17, 16, 8.5f, 185, 355, 7.5f, 0.8f);
}

/* Restart: a ring open at the top right, an arrow's head where it ends. */
static void restart_mark(const struct pen *p) {
    arc(p, 16, 16.5f, 8.5f, 50, 340, 2.6f, 2.6f);
    tri(p, 12, 3.5f, 12, 12.5f, 19.5f, 8, FLAT);
}

/* Shut down: the power mark, a ring open at the top with a bar through it. */
static void power_mark(const struct pen *p) {
    arc(p, 16, 17, 8.5f, 35, 325, 2.6f, 2.6f);
    box(p, 14.7f, 5, 2.6f, 11, 1.3f, FLAT);
}

/* A memory module: the board, four chips on it, the contacts along its edge. */
static void memory(const struct pen *p) {
    box(p, 3, 9, 26, 13, 2, 0xff3f9b6bu);
    for (int i = 0; i < 4; i++) {
        box(p, 5.5f + 6.0f * (float)i, 11.5f, 4, 6, 0.8f, 0xff2b3340u);
    }
    for (int i = 0; i < 8; i++) {
        box(p, 4.5f + 3.0f * (float)i, 22, 1.8f, 3, 0.4f, 0xffd9b24cu);
    }
}

/* A drive nothing can be read from: the drive, and at its corner an amber
 * dot with a question mark made of a hook and a point. */
static void blank_disk(const struct pen *p) {
    drive(p);
    dot(p, 24, 9, 6.5f, 0xfff0a030u);
    box(p, 21.5f, 5.5f, 5, 1.8f, 0.9f, 0xffffffffu);
    box(p, 24.8f, 5.5f, 1.8f, 4, 0.9f, 0xffffffffu);
    box(p, 23.2f, 8.2f, 1.8f, 2.6f, 0.9f, 0xffffffffu);
    dot(p, 24.1f, 12.4f, 1.0f, 0xffffffffu);
}

static const icon_painter painters[ICON_COUNT] = {
    [ICON_FOLDER] = folder,     [ICON_DRIVE] = drive,       [ICON_DISKS] = disks,
    [ICON_HOME] = home,         [ICON_TRASH] = trash,       [ICON_TRACKER] = tracker,
    [ICON_MEDIA] = media,       [ICON_TERMINAL] = terminal, [ICON_PREFERENCES] = preferences,
    [ICON_BROWSER] = browser,   [ICON_MAIL] = mail,         [ICON_TEXT] = text,
    [ICON_MONITOR] = monitor,   [ICON_CALENDAR] = calendar, [ICON_APP] = app,
    [ICON_SLEEP] = sleep_mark,  [ICON_RESTART] = restart_mark, [ICON_POWER] = power_mark,
    [ICON_MEMORY] = memory,     [ICON_BLANK_DISK] = blank_disk,
    [ICON_FIREFOX] = browser,   [ICON_VLC] = media,
    [ICON_TRASH_FULL] = trash,  [ICON_EXTERNAL] = drive,    [ICON_REMOVABLE] = drive,
    [ICON_DOCUMENTS] = folder,  [ICON_APPLICATIONS] = folder, [ICON_SYSTEM_FOLDER] = folder,
};

#define SIZES 3u
static const struct canvas *pictures[ICON_COUNT][SIZES]; /* each icon's pictures, as they were given */

void icon_use_picture(enum icon which, const struct canvas *picture) {
    bool good = picture != NULL && picture->px != NULL && picture->width > 0 && picture->height > 0;
    if ((unsigned)which >= ICON_COUNT) {
        return;
    }
    for (uint32_t i = 0; i < SIZES; i++) {
        if (!good) {
            pictures[which][i] = NULL; /* NULL takes them all away */
        } else if (pictures[which][i] == NULL || i == SIZES - 1u) {
            pictures[which][i] = picture;
            return;
        }
    }
}

/* The picture to draw icon `which` from at `size`: the smallest that is at
 * least that wide, or the widest there is; NULL with none. */
static const struct canvas *picture_for(enum icon which, int32_t size) {
    const struct canvas *best = NULL;
    for (uint32_t i = 0; i < SIZES; i++) {
        const struct canvas *p = pictures[which][i];
        bool enough = p != NULL && p->width >= size, best_enough = best != NULL && best->width >= size;
        if (p != NULL && (best == NULL || (enough && (!best_enough || p->width < best->width)) || (!best_enough && p->width > best->width))) {
            best = p;
        }
    }
    return best;
}

/* The file each of the desktop's own icons is read from; NULL for one that is only drawn. */
static const char *const file_name[ICON_COUNT] = {
    [ICON_FOLDER] = "folder",       [ICON_DRIVE] = "drive",           [ICON_DISKS] = "computer",       [ICON_HOME] = "home",
    [ICON_TRASH] = "trash",         [ICON_TRASH_FULL] = "trash-full", [ICON_TRACKER] = "folder",       [ICON_TERMINAL] = "terminal",
    [ICON_MEMORY] = "memory",       [ICON_EXTERNAL] = "external",     [ICON_REMOVABLE] = "removable",  [ICON_DOCUMENTS] = "documents",
    [ICON_APPLICATIONS] = "applications", [ICON_SYSTEM_FOLDER] = "system-folder",
};

uint32_t icons_load(const char *dir) {
    static const char *const sizes[SIZES] = {"32", "64", "128"};
    static struct canvas loaded[ICON_COUNT][SIZES]; /* they live as long as the program */
    uint32_t read = 0;
    for (uint32_t which = 0; which < ICON_COUNT; which++) {
        for (uint32_t i = 0; i < SIZES && file_name[which] != NULL; i++) {
            char path[256];
            snprintf(path, sizeof path, "%s/%s/%s.png", dir, sizes[i], file_name[which]);
            if (loaded[which][i].px == NULL && picture_load_see_through(path, &loaded[which][i]) == 0) {
                icon_use_picture((enum icon)which, &loaded[which][i]);
                read++;
            }
        }
    }
    return read;
}

void icon_draw(struct canvas *c, enum icon which, int32_t x, int32_t y, int32_t size) {
    const struct pen p = {c, (float)x, (float)y, (float)size / 32.0f};
    const struct canvas *picture = (unsigned)which < ICON_COUNT && size > 0 ? picture_for(which, size) : NULL;
    if (picture != NULL) {
        canvas_scale_over(c, (struct canvas_rect){x, y, size, size}, picture, (struct canvas_rect){0, 0, picture->width, picture->height});
    } else if ((unsigned)which < ICON_COUNT && painters[which] != NULL && size > 0) {
        painters[which](&p);
    }
}

/* What a shortcut file calls each icon it may ask for; NULL for the others. */
static const char *const shortcut_name[ICON_COUNT] = {
    [ICON_FOLDER] = "folder",       [ICON_DRIVE] = "drive",         [ICON_DISKS] = "computer",     [ICON_HOME] = "home",
    [ICON_TRASH] = "trash",         [ICON_TRACKER] = "files",       [ICON_MEDIA] = "media",        [ICON_TERMINAL] = "terminal",
    [ICON_PREFERENCES] = "settings", [ICON_BROWSER] = "browser",    [ICON_MAIL] = "mail",          [ICON_TEXT] = "text",
    [ICON_MONITOR] = "monitor",     [ICON_CALENDAR] = "calendar",   [ICON_APP] = "app",            [ICON_MEMORY] = "memory",
    [ICON_FIREFOX] = "firefox",     [ICON_VLC] = "vlc",             [ICON_EXTERNAL] = "external",  [ICON_REMOVABLE] = "removable",
    [ICON_DOCUMENTS] = "documents", [ICON_APPLICATIONS] = "applications", [ICON_SYSTEM_FOLDER] = "system-folder",
};

enum icon icon_named(const char *name) {
    for (uint32_t which = 0; name != NULL && which < ICON_COUNT; which++) {
        if (shortcut_name[which] != NULL && strcasecmp(shortcut_name[which], name) == 0) {
            return (enum icon)which;
        }
    }
    return ICON_APP;
}

const char *icon_shortcut_name(enum icon which) {
    return (uint32_t)which < ICON_COUNT && shortcut_name[which] != NULL ? shortcut_name[which] : "";
}
