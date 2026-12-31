/* The Music player's window drawn (plan E4.15): three sheets of the theme's
 * glass under the menu bar, in the look's own ink. Every box comes from
 * layout.h, which also answers the presses. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "effects.h"
#include "label.h"
#include "look.h"

#define TEXT_PX 13.0f
#define TITLE_PX 15.0f
#define SHEET_ALPHA 96
#define SHEET_RADIUS 10
#define KNOB 6 /* half a knob's side */

_Static_assert(LAYOUT_PRESETS == EQUALISER_PRESETS && LAYOUT_SLIDERS == EQUALISER_BANDS + 1u, "the layout's presets and sliders are the equaliser's");

/* The one colour that is the player's own: what is on, filled or playing. */
static canvas_color accent(void) {
    return canvas_rgba(46, 204, 180, 255);
}

static canvas_color ink_on_accent(void) {
    return canvas_rgba(10, 30, 28, 255);
}

/* A box inside a sheet made the sheet's plain glass again, to be drawn on anew. */
static void wipe(struct canvas_rect box) {
    canvas_fill(&app.win.canvas, box, UI_PAPER);
    canvas_fill_over(&app.win.canvas, box, look_field(SHEET_ALPHA));
}

/* Whether the first `chars` characters of the text (and "..." when that is not all) are no wider than `width`; they are left in `fitted`. */
static bool fits(const char *text, size_t chars, float px, int32_t width, char fitted[LABEL_TITLE + 4u]) {
    label_cut(text, chars, fitted, LABEL_TITLE + 4u);
    return canvas_text_width(&app.font, px, fitted) <= width;
}

/* The most characters of the text that fit `width` (with "..." after them), found by halving, left in `fitted`. */
static void cut_to_fit(const char *text, float px, int32_t width, char fitted[LABEL_TITLE + 4u]) {
    size_t enough = 0, too_many = label_characters(text);
    while (too_many - enough > 1u) {
        size_t middle = enough + (too_many - enough) / 2u;
        if (fits(text, middle, px, width, fitted)) {
            enough = middle;
        } else {
            too_many = middle;
        }
    }
    (void)fits(text, enough, px, width, fitted);
}

/* Text with its baseline `down` rows into the box, cut to the box's width when it is wider. */
static void text_in(struct canvas_rect box, int32_t down, float px, const char *text, canvas_color color) {
    char fitted[LABEL_TITLE + 4u];
    if (!fits(text, label_characters(text), px, box.w, fitted)) {
        cut_to_fit(text, px, box.w, fitted);
    }
    (void)canvas_text(&app.win.canvas, &app.font, box.x, box.y + down, px, fitted, color);
}

/* Text centred in a box. */
static void text_centred(struct canvas_rect box, float px, const char *text, canvas_color color) {
    int32_t x = box.x + (box.w - canvas_text_width(&app.font, px, text)) / 2;
    (void)canvas_text(&app.win.canvas, &app.font, x, box.y + box.h / 2 + (int32_t)(px * 0.36f), px, text, color);
}

/* A button with its word, lit when what it stands for is on. */
static void button(struct canvas_rect box, const char *word, bool lit) {
    canvas_round_rect(&app.win.canvas, box, 8, lit ? accent() : look_field(200));
    text_centred(box, TEXT_PX, word, lit ? ink_on_accent() : look_ink());
}

/* ── the transport ─────────────────────────────────────────────────────── */

/* The name of what plays, or what the player is for when nothing does. */
static void draw_the_title(void) {
    struct canvas_rect box = layout_box(LAYOUT_TITLE, 0);
    bool something = app.list.current != PLAYLIST_NONE && app.now.title[0] != '\0';
    wipe(box);
    text_in(box, 17, TITLE_PX, something ? app.now.title : "Music", look_ink());
}

static void draw_the_clock(void) {
    struct canvas_rect box = layout_box(LAYOUT_CLOCK, 0);
    char at[LABEL_CLOCK], of[LABEL_CLOCK], both[2u * LABEL_CLOCK + 16u];
    bool stopped = app.now.state == PLAYER_STOPPED;
    label_clock(stopped ? 0 : app.now.position_ms, at);
    label_clock(stopped && app.list.current == PLAYLIST_NONE ? 0 : app.now.duration_ms, of);
    snprintf(both, sizeof both, "%s / %s%s", at, of, app.now.state == PLAYER_PAUSED ? "   paused" : "");
    wipe(box);
    text_in(box, 16, TEXT_PX, both, look_grey());
}

/* The spectrum: a bar a band on a dark plate, in the accent. */
static void draw_the_spectrum(void) {
    struct canvas_rect box = layout_box(LAYOUT_SPECTRUM, 0);
    int32_t pitch = (box.w - 8) / (int32_t)PLAYER_BANDS, tallest = box.h - 8;
    wipe(box);
    canvas_round_rect(&app.win.canvas, box, 6, canvas_rgba(14, 17, 24, 230));
    for (uint32_t b = 0; b < PLAYER_BANDS; b++) {
        int32_t h = (int32_t)(app.bands[b] * (float)tallest);
        struct canvas_rect bar = {box.x + 4 + (int32_t)b * pitch, box.y + box.h - 4 - h, pitch - 1, h};
        canvas_fill(&app.win.canvas, bar, accent());
    }
}

/* The seek bar: a line, filled as far as the track has played. */
static void draw_the_seek_bar(void) {
    struct canvas_rect box = layout_box(LAYOUT_SEEK, 0), line = {box.x, box.y + box.h / 2 - 3, box.w, 6};
    bool stopped = app.now.state == PLAYER_STOPPED;
    wipe(box);
    canvas_round_rect(&app.win.canvas, line, 3, look_field(170));
    line.w = stopped ? 0 : layout_seek_filled(app.now.position_ms, app.now.duration_ms);
    canvas_round_rect(&app.win.canvas, line, 3, accent());
}

static void draw_the_buttons(void) {
    button(layout_box(LAYOUT_PREVIOUS, 0), "Prev", false);
    button(layout_box(LAYOUT_PLAY, 0), app.now.state == PLAYER_PLAYING ? "Pause" : "Play", app.now.state == PLAYER_PLAYING);
    button(layout_box(LAYOUT_STOP, 0), "Stop", false);
    button(layout_box(LAYOUT_NEXT, 0), "Next", false);
    button(layout_box(LAYOUT_SHUFFLE, 0), "Shuffle", app.list.shuffle);
    button(layout_box(LAYOUT_REPEAT, 0), "Repeat", app.list.repeat);
}

/* The volume: a line filled up to its knob. */
static void draw_the_volume(void) {
    struct canvas_rect box = layout_box(LAYOUT_VOLUME, 0);
    int32_t knob = layout_volume_x(app.conf.volume), from = layout_volume_x(0), to = layout_volume_x(LAYOUT_VOLUME_MAX);
    int32_t middle = box.y + box.h / 2;
    wipe(box);
    canvas_round_rect(&app.win.canvas, (struct canvas_rect){from, middle - 2, to - from, 4}, 2, look_field(170));
    canvas_round_rect(&app.win.canvas, (struct canvas_rect){from, middle - 2, knob - from, 4}, 2, accent());
    canvas_round_rect(&app.win.canvas, (struct canvas_rect){knob - KNOB, middle - KNOB, 2 * KNOB, 2 * KNOB}, KNOB, look_ink());
}

/* ── the equaliser ─────────────────────────────────────────────────────── */

/* Whether the settings are preset `index`'s, band for band. */
static bool preset_is_set(uint32_t index) {
    const struct equaliser_settings *set = &equaliser_preset(index)->set;
    return set->preamp_db == app.conf.eq.preamp_db && memcmp(set->band_db, app.conf.eq.band_db, sizeof set->band_db) == 0;
}

static void draw_the_switch_and_presets(void) {
    button(layout_box(LAYOUT_SWITCH, 0), app.conf.eq.on ? "On" : "Off", app.conf.eq.on);
    for (uint32_t i = 0; i < LAYOUT_PRESETS; i++) {
        button(layout_box(LAYOUT_PRESET, i), equaliser_preset(i)->name, preset_is_set(i));
    }
}

/* What slider `index` is set to: the preamp first, then the bands. */
static float slider_db(uint32_t index) {
    return index == 0 ? app.conf.eq.preamp_db : app.conf.eq.band_db[index - 1u];
}

/* One slider: its track, the part between 0 dB and its knob filled, the knob, and its name under it. */
static void draw_a_slider(uint32_t index) {
    struct canvas_rect column = layout_box(LAYOUT_SLIDER, index), track = layout_slider_track(index);
    int32_t knob = layout_knob_y(slider_db(index)), zero = layout_knob_y(0.0f), x = track.x + track.w / 2;
    char name[LABEL_SHORT] = "Pre";
    if (index > 0) {
        label_band(equaliser_centre(index - 1u), name);
    }
    canvas_round_rect(&app.win.canvas, track, 2, look_field(170));
    canvas_fill(&app.win.canvas, (struct canvas_rect){track.x, knob < zero ? knob : zero, track.w, knob < zero ? zero - knob : knob - zero},
                app.conf.eq.on ? accent() : look_grey());
    canvas_round_rect(&app.win.canvas, (struct canvas_rect){x - KNOB, knob - KNOB, 2 * KNOB, 2 * KNOB}, KNOB, look_ink());
    text_centred((struct canvas_rect){column.x, column.y + column.h - 18, column.w, 16}, 11.0f, name, look_grey());
}

static void draw_the_equaliser(void) {
    draw_the_switch_and_presets();
    for (uint32_t i = 0; i < LAYOUT_SLIDERS; i++) {
        draw_a_slider(i);
    }
}

/* ── the playlist ──────────────────────────────────────────────────────── */

/* One row: the entry's number and name, its length at the right; the
 * current one in the accent, the selected one on a plate. */
static void draw_a_row(uint32_t row, uint32_t index) {
    struct canvas_rect box = layout_box(LAYOUT_ROW, row), name = {box.x + 8, box.y, box.w - 76, box.h};
    const struct playlist_entry *e = &app.list.entry[index];
    bool current = (int32_t)index == app.list.current;
    char words[LABEL_TITLE + 16u], title[LABEL_TITLE], length[LABEL_CLOCK];
    if ((int32_t)index == app.selected) {
        canvas_round_rect(&app.win.canvas, box, 5, look_field(150));
    }
    label_title(NULL, NULL, e->path, title, sizeof title);
    snprintf(words, sizeof words, "%u. %s", index + 1u, title);
    label_clock(e->duration_ms, length);
    text_in(name, 15, TEXT_PX, words, current ? accent() : look_ink());
    text_in((struct canvas_rect){box.x + box.w - 60, box.y, 56, box.h}, 15, TEXT_PX, length, look_grey());
}

static void draw_the_playlist(void) {
    if (app.list.count == 0) {
        text_centred(layout_sheet(2), TEXT_PX, "The playlist is empty: File, Add files...", look_grey());
    }
    for (uint32_t row = 0; row < LAYOUT_ROWS && app.top + row < app.list.count; row++) {
        draw_a_row(row, app.top + row);
    }
}

/* The line at the foot: what went wrong, or how much there is. */
static void draw_the_note(void) {
    char count[APP_NOTE];
    snprintf(count, sizeof count, "%u in the playlist", app.list.count);
    text_in(layout_box(LAYOUT_NOTE, 0), 15, TEXT_PX, app.note[0] != '\0' ? app.note : count, look_grey());
}

/* ── the whole ─────────────────────────────────────────────────────────── */

static void damage(struct canvas_rect box) {
    ui_damage(&app.ui, &app.win, box);
}

void draw_the_moment(void) {
    draw_the_title();
    draw_the_clock();
    draw_the_spectrum();
    draw_the_seek_bar();
    damage(layout_sheet(0));
}

/* Everything under the tab, the menu last. */
static void draw_it_all_once(struct canvas_rect all) {
    canvas_fill(&app.win.canvas, all, UI_PAPER);
    for (uint32_t sheet = 0; sheet < 3u; sheet++) {
        canvas_round_rect(&app.win.canvas, layout_sheet(sheet), SHEET_RADIUS, look_field(SHEET_ALPHA));
    }
    draw_the_moment();
    draw_the_buttons();
    draw_the_volume();
    draw_the_equaliser();
    draw_the_playlist();
    draw_the_note();
    ui_menu_draw(&app.menu, &app.win.canvas);
}

void draw_everything(void) {
    struct canvas_rect all = {0, UI_CONTENT_TOP, LAYOUT_W, LAYOUT_H - UI_CONTENT_TOP};
    do { /* said as a list where the desktop takes one (plan E2.17) */
        ui_draw_begin(&app.ui, &app.win);
        draw_it_all_once(all);
    } while (!ui_draw_end(&app.ui, &app.win));
    damage(all);
}
