/* theme — the live themes (Matt, 2026-12-24): a wallpaper and a shade of
 * the glass that follow the clock. Each theme is a season (Spring, Summer,
 * Fall, Winter Live Theme); through its day the sky goes from night over a
 * yellow sunrise to a white day, then yellow, pink and purple at sunset and
 * dark blue all night, and the glass of windows takes the same shade over
 * the season's own (green in spring, blue in summer, yellow in fall, white
 * in winter). At night the shade is dark, and text is to be light on it
 * (`dark`).
 *
 * A look is worked out from the minute of the day alone, between a few
 * moments set by the season's sunrise and sunset, so it can be made anew as
 * often as wanted and drifts instead of jumping. Pure. */
#ifndef RIO_CANVAS_THEME_H
#define RIO_CANVAS_THEME_H

#include <stdbool.h>
#include <stdint.h>

enum theme { THEME_NONE, THEME_SPRING, THEME_SUMMER, THEME_FALL, THEME_WINTER, THEME_COUNT };

#define THEME_NAME_ROOM 16u
#define THEME_DAY_MINUTES 1440u

struct theme_rgb {
    uint8_t r, g, b;
};

/* How a theme looks at one minute of the day. */
struct theme_look {
    struct theme_rgb sky_top, sky_foot; /* the sky, top to foot */
    struct theme_rgb glow;              /* the sun's light, or the moon's */
    float glow_x, glow_y;               /* where it stands, as shares of the picture */
    struct theme_rgb land;              /* the season's land, in that light */
    float stars;                        /* 0 by day .. 1 in the night */
    struct theme_rgb shade;             /* the glass's tint */
    bool dark;                          /* the shade is dark: text on it is light */
};

/* A theme's word in the settings ("spring"; "" for none), its name for a
 * person ("Spring Live Theme"), and the theme a word names (THEME_NONE for
 * anything else, NULL included). */
const char *theme_word(enum theme t);
const char *theme_title(enum theme t);
enum theme theme_named(const char *word);

/* The look at `minute` of the day (taken modulo a day). THEME_NONE and
 * anything that is no theme look as plain day does: white glass, not dark. */
struct theme_look theme_look_at(enum theme t, uint32_t minute);

#endif
