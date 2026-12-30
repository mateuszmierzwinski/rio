/* app — what the Music player's window keeps (plan E4.15), shared by the
 * file that acts on events (music_main.c) and the one that draws
 * (music_draw.c). All of it is the window's thread's own; the sound is
 * behind player.h. */
#ifndef RIO_MUSIC_APP_H
#define RIO_MUSIC_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "conf.h"
#include "layout.h"
#include "player.h"
#include "playlist.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"

#define APP_NOTE 128u

struct app {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct playlist list;
    struct conf conf;        /* the volume and the equaliser, as the file keeps them */
    bool conf_changed;       /* and not yet written */
    struct player_now now;   /* what plays, as it was at the last look */
    float bands[PLAYER_BANDS]; /* the spectrum's bars */
    int32_t selected;        /* the playlist's entry a press marked, or PLAYLIST_NONE */
    uint32_t top;            /* the first entry shown */
    uint32_t buttons;        /* the pointer's, at the last event */
    struct layout_hit held;  /* the slider or bar the pointer holds */
    int32_t clicked;         /* the entry pressed last, for the double click */
    int64_t clicked_at_ms;
    char note[APP_NOTE];     /* the line at the window's foot */
    bool closing;
};

extern struct app app;

/* The whole window: its three sheets, then the menu over them. */
void draw_everything(void);

/* What moves while a track plays: its name, the clock, the spectrum, the seek bar. */
void draw_the_moment(void);

#endif
