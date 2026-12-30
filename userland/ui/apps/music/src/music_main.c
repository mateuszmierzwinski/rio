/* rio-music — Music (plan E4.15): a compact player of music files with a
 * transport, a ten-band equaliser and a playlist, in RIO's glass.
 *
 *   rio-music [files or .m3u playlists...]
 *
 * The files named are put in the playlist and the first is played. Sound is
 * decoded by the system's FFmpeg on a thread of its own, goes through the
 * equaliser and into a stream of the sound server (player.h); this file is
 * the window: what a press, a key or a menu item does, and what happens by
 * itself as a track plays. Drawing is music_draw.c's, every box layout.h's.
 *
 * Keys: Space play or pause, Left and Right 5 s back and on, Up and Down
 * the volume, N and P the next and the previous, Delete removes the
 * selected entry. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "chooser.h"
#include "label.h"
#include "measure.h"
#include "store.h"

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0
#endif

#define FRAME_MS 33         /* the clock, the seek bar and the spectrum, thirty times a second */
#define MEASURING_MS 5      /* the wait for events while durations are being looked up */
#define DOUBLE_CLICK_MS 400
#define SEEK_STEP_MS 5000
#define VOLUME_STEP 5u
#define WHEEL_UP 8u /* the pointer's buttons, as the display server sends a notch of the wheel */
#define WHEEL_DOWN 16u
#define WHEEL_ROWS 3
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_DELETE 0xffffu

struct app app = {.selected = PLAYLIST_NONE, .clicked = PLAYLIST_NONE};

/* Something a key, a menu item or a pressed part does. `index` says which
 * of several (a preset, a playlist row); most take no notice of it. */
typedef void (*action)(uint32_t index);

/* What stands for an action: a key's symbol, a menu item's id, a part of the window. */
struct binding {
    uint32_t key;
    action act;
    uint32_t index;
};

static const struct binding *bound(const struct binding *b, size_t n, uint32_t key) {
    for (size_t i = 0; i < n; i++) {
        if (b[i].key == key) {
            return &b[i];
        }
    }
    return NULL;
}

static int64_t milliseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ── playing ───────────────────────────────────────────────────────────── */

/* Entry `index` made current and played from its start, and brought into view. */
static void play_entry(uint32_t index) {
    if (!playlist_set_current(&app.list, index)) {
        return;
    }
    player_play(app.list.entry[index].path);
    app.note[0] = '\0';
    app.top = layout_scroll_to(app.top, app.list.count, index);
}

static void stop_playing(uint32_t unused) {
    (void)unused;
    player_stop();
}

/* The entry after the current one; at the list's end playing stops. */
static void play_next(uint32_t unused) {
    int32_t to = playlist_next(&app.list);
    (void)unused;
    if (to != PLAYLIST_NONE) {
        play_entry((uint32_t)to);
    } else {
        player_stop();
    }
}

static void play_previous(uint32_t unused) {
    int32_t to = playlist_previous(&app.list);
    (void)unused;
    if (to != PLAYLIST_NONE) {
        play_entry((uint32_t)to);
    }
}

/* With nothing playing, Play starts the selected entry, else the current one again, else the first. */
static void start_something(void) {
    if (app.selected != PLAYLIST_NONE) {
        play_entry((uint32_t)app.selected);
    } else if (app.list.current != PLAYLIST_NONE) {
        play_entry((uint32_t)app.list.current);
    } else {
        play_next(0);
    }
}

static void play_or_pause(uint32_t unused) {
    (void)unused;
    if (app.now.state == PLAYER_STOPPED) {
        start_something();
    } else {
        player_pause(app.now.state == PLAYER_PLAYING);
    }
}

static void toggle_shuffle(uint32_t unused) {
    (void)unused;
    playlist_set_shuffle(&app.list, !app.list.shuffle);
}

static void toggle_repeat(uint32_t unused) {
    (void)unused;
    app.list.repeat = !app.list.repeat;
}

static void seek_back(uint32_t unused) {
    (void)unused;
    player_seek(app.now.position_ms - SEEK_STEP_MS);
}

static void seek_on(uint32_t unused) {
    (void)unused;
    player_seek(app.now.position_ms + SEEK_STEP_MS);
}

/* ── the volume and the equaliser ──────────────────────────────────────── */

static void set_the_volume(uint32_t percent) {
    app.conf.volume = percent > CONF_VOLUME_MAX ? CONF_VOLUME_MAX : percent;
    player_set_volume(app.conf.volume);
    app.conf_changed = true;
}

static void volume_up(uint32_t unused) {
    (void)unused;
    set_the_volume(app.conf.volume + VOLUME_STEP);
}

static void volume_down(uint32_t unused) {
    (void)unused;
    set_the_volume(app.conf.volume > VOLUME_STEP ? app.conf.volume - VOLUME_STEP : 0);
}

/* The equaliser's settings, as they are now, given to the player and kept for the file. */
static void the_equaliser_changed(void) {
    player_set_equaliser(&app.conf.eq);
    app.conf_changed = true;
}

static void toggle_the_equaliser(uint32_t unused) {
    (void)unused;
    app.conf.eq.on = !app.conf.eq.on;
    the_equaliser_changed();
}

/* A preset's settings taken, and the equaliser switched on to hear them. */
static void choose_a_preset(uint32_t index) {
    const struct equaliser_preset *preset = equaliser_preset(index);
    if (preset != NULL) {
        app.conf.eq = preset->set;
        the_equaliser_changed();
    }
}

/* Slider `index` (0 the preamp, then the bands) set to `db`. */
static void set_a_slider(uint32_t index, float db) {
    float *setting = index == 0 ? &app.conf.eq.preamp_db : &app.conf.eq.band_db[index - 1u];
    if (index < LAYOUT_SLIDERS && *setting != equaliser_clamp_db(db)) {
        *setting = equaliser_clamp_db(db);
        the_equaliser_changed();
    }
}

/* ── the playlist ──────────────────────────────────────────────────────── */

/* A file put in the playlist, or a playlist's entries; how many were added. */
static uint32_t add_a_path(const char *path) {
    if (store_is_playlist(path)) {
        return store_load_playlist(&app.list, path);
    }
    return playlist_add(&app.list, path) ? 1u : 0u;
}

/* Where the chooser starts: the home's Music folder. */
static const char *music_folder(void) {
    static char folder[PLAYLIST_PATH];
    const char *home = getenv("HOME");
    snprintf(folder, sizeof folder, "%s/Music", home != NULL && home[0] == '/' ? home : "/root");
    return folder;
}

/* File, Add files...: the chooser gives one file a time; a playlist chosen there adds its entries. */
static void add_files(uint32_t unused) {
    char path[PLAYLIST_PATH];
    (void)unused;
    if (chooser_open(music_folder(), path, sizeof path)) {
        uint32_t added = add_a_path(path);
        snprintf(app.note, sizeof app.note, added != 0 ? "Added %u" : "Nothing was added (the playlist holds %u at the most)",
                 added != 0 ? added : PLAYLIST_MAX);
    }
}

/* File, Open playlist...: the list is replaced by the file's. */
static void open_a_playlist(uint32_t unused) {
    char path[PLAYLIST_PATH];
    (void)unused;
    if (!chooser_open(music_folder(), path, sizeof path)) {
        return;
    }
    player_stop();
    playlist_clear(&app.list);
    app.selected = PLAYLIST_NONE, app.clicked = PLAYLIST_NONE, app.top = 0;
    snprintf(app.note, sizeof app.note, "%u entries from %.80s", store_load_playlist(&app.list, path), label_file_name(path));
}

static void save_the_playlist(uint32_t unused) {
    char path[PLAYLIST_PATH];
    (void)unused;
    if (chooser_save(music_folder(), "playlist.m3u", path, sizeof path)) {
        bool saved = store_save_playlist(&app.list, path);
        snprintf(app.note, sizeof app.note, saved ? "Saved as %.80s" : "Not saved: %.80s", saved ? label_file_name(path) : strerror(errno));
    }
}

/* Delete: the selected entry leaves the list; playing stops when it was the one playing. */
static void remove_the_selected(uint32_t unused) {
    bool playing_it = app.selected != PLAYLIST_NONE && app.selected == app.list.current;
    (void)unused;
    if (app.selected == PLAYLIST_NONE || !playlist_remove(&app.list, (uint32_t)app.selected)) {
        return;
    }
    if (playing_it) {
        player_stop();
    }
    app.selected = app.selected < (int32_t)app.list.count ? app.selected : (int32_t)app.list.count - 1;
    app.clicked = PLAYLIST_NONE;
    app.top = layout_scroll(app.top, app.list.count, 0);
}

/* A press on a shown row selects its entry; a second press soon after plays it. */
static void press_a_row(uint32_t row) {
    int32_t index = (int32_t)(app.top + row);
    int64_t now = milliseconds();
    if (index >= (int32_t)app.list.count) {
        app.selected = PLAYLIST_NONE;
        return;
    }
    if (index == app.clicked && now - app.clicked_at_ms < DOUBLE_CLICK_MS) {
        app.clicked = PLAYLIST_NONE;
        play_entry((uint32_t)index);
    } else {
        app.clicked = index, app.clicked_at_ms = now;
    }
    app.selected = index;
}

static void close_the_window(uint32_t unused) {
    (void)unused;
    app.closing = true;
}

/* ── the menu bar ──────────────────────────────────────────────────────── */

enum { ID_ADD = 1, ID_OPEN, ID_SAVE, ID_CLOSE, ID_PLAY, ID_STOP, ID_PREVIOUS, ID_NEXT, ID_SHUFFLE, ID_REPEAT, ID_SWITCH, ID_PRESET = 100 };

#define SHUFFLE_ITEM 5u /* where the marked items stand in their lists */
#define REPEAT_ITEM 6u
#define SWITCH_ITEM 0u
#define FIRST_PRESET_ITEM 2u

static struct ui_menu_item file_items[] = {{"Add files...", ID_ADD, false}, {"Open playlist...", ID_OPEN, false},
                                           {"Save playlist...", ID_SAVE, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item playback_items[] = {{"Play/Pause", ID_PLAY, false}, {"Stop", ID_STOP, false}, {"Previous", ID_PREVIOUS, false},
                                               {"Next", ID_NEXT, false}, {NULL, 0, false}, {"Shuffle", ID_SHUFFLE, false},
                                               {"Repeat", ID_REPEAT, false}};
static struct ui_menu_item equaliser_items[FIRST_PRESET_ITEM + EQUALISER_PRESETS] = {{"On", ID_SWITCH, false}, {NULL, 0, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 5}, {"Playback", playback_items, 7},
                                        {"Equaliser", equaliser_items, FIRST_PRESET_ITEM + EQUALISER_PRESETS}};

static const struct binding menu_actions[] = {
    {ID_ADD, add_files, 0},          {ID_OPEN, open_a_playlist, 0},  {ID_SAVE, save_the_playlist, 0}, {ID_CLOSE, close_the_window, 0},
    {ID_PLAY, play_or_pause, 0},     {ID_STOP, stop_playing, 0},     {ID_PREVIOUS, play_previous, 0}, {ID_NEXT, play_next, 0},
    {ID_SHUFFLE, toggle_shuffle, 0}, {ID_REPEAT, toggle_repeat, 0},  {ID_SWITCH, toggle_the_equaliser, 0},
    {ID_PRESET, choose_a_preset, 0}, {ID_PRESET + 1, choose_a_preset, 1}, {ID_PRESET + 2, choose_a_preset, 2},
    {ID_PRESET + 3, choose_a_preset, 3}, {ID_PRESET + 4, choose_a_preset, 4},
};

/* The Equaliser menu's presets by their names, once. */
static void name_the_presets(void) {
    for (uint32_t i = 0; i < EQUALISER_PRESETS; i++) {
        equaliser_items[FIRST_PRESET_ITEM + i] = (struct ui_menu_item){equaliser_preset(i)->name, ID_PRESET + i, false};
    }
}

/* The marks of the items that are on or off, as things are now. */
static void mark_the_menus(void) {
    playback_items[SHUFFLE_ITEM].checked = app.list.shuffle;
    playback_items[REPEAT_ITEM].checked = app.list.repeat;
    equaliser_items[SWITCH_ITEM].checked = app.conf.eq.on;
}

/* ── events ────────────────────────────────────────────────────────────── */

static const struct binding keys[] = {
    {' ', play_or_pause, 0}, {KEY_LEFT, seek_back, 0}, {KEY_RIGHT, seek_on, 0},  {KEY_UP, volume_up, 0},
    {KEY_DOWN, volume_down, 0}, {'n', play_next, 0},   {'N', play_next, 0},      {'p', play_previous, 0},
    {'P', play_previous, 0}, {KEY_DELETE, remove_the_selected, 0},
};

/* What a press on a part does at once; the bars and sliders are held instead (hold). */
static const struct binding presses[] = {
    {LAYOUT_PREVIOUS, play_previous, 0}, {LAYOUT_PLAY, play_or_pause, 0},      {LAYOUT_STOP, stop_playing, 0},
    {LAYOUT_NEXT, play_next, 0},         {LAYOUT_SHUFFLE, toggle_shuffle, 0},  {LAYOUT_REPEAT, toggle_repeat, 0},
    {LAYOUT_SWITCH, toggle_the_equaliser, 0}, {LAYOUT_PRESET, choose_a_preset, 0}, {LAYOUT_ROW, press_a_row, 0},
};

#define COUNT(table) (sizeof(table) / sizeof((table)[0]))

/* The window drawn again with the player's state of this moment. */
static void show_it_all(void) {
    player_now(&app.now);
    mark_the_menus();
    draw_everything();
}

/* The held slider or the volume follows the pointer. */
static void drag_to(int32_t x, int32_t y) {
    if (app.held.part == LAYOUT_SLIDER) {
        set_a_slider(app.held.index, layout_db_at(y));
    } else if (app.held.part == LAYOUT_VOLUME) {
        set_the_volume(layout_volume_at(x));
    }
}

/* A press: the seek bar moves the track there, a slider or the volume is
 * held and follows the pointer, anything else does what it says. */
static void on_press(int32_t x, int32_t y) {
    struct layout_hit hit = layout_at(x, y);
    const struct binding *b = bound(presses, COUNT(presses), hit.part);
    if (hit.part == LAYOUT_SEEK) {
        player_seek(layout_seek_at(x, app.now.duration_ms));
    } else if (hit.part == LAYOUT_SLIDER || hit.part == LAYOUT_VOLUME) {
        app.held = hit;
        drag_to(x, y);
    } else if (b != NULL) {
        b->act(hit.index);
    }
}

/* A notch of the wheel: the volume over its bar, a dB over a slider, three rows of the playlist anywhere else. */
static void turn_the_wheel(int32_t x, int32_t y, bool up) {
    struct layout_hit hit = layout_at(x, y);
    if (hit.part == LAYOUT_VOLUME) {
        up ? volume_up(0) : volume_down(0);
    } else if (hit.part == LAYOUT_SLIDER) {
        float db = hit.index == 0 ? app.conf.eq.preamp_db : app.conf.eq.band_db[hit.index - 1u];
        set_a_slider(hit.index, db + (up ? 1.0f : -1.0f));
    } else {
        app.top = layout_scroll(app.top, app.list.count, up ? -WHEEL_ROWS : WHEEL_ROWS);
    }
}

/* A pointer event the menu left: the wheel, a press, or a drag of what is held. */
static void on_the_window(const struct window_event *ev, bool pressed) {
    if ((ev->buttons & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        turn_the_wheel(ev->x, ev->y, (ev->buttons & WHEEL_UP) != 0);
    } else if (pressed) {
        on_press(ev->x, ev->y);
    } else if ((ev->buttons & 1u) != 0 && app.held.part != LAYOUT_NOTHING) {
        drag_to(ev->x, ev->y);
    } else {
        app.held.part = (ev->buttons & 1u) != 0 ? app.held.part : LAYOUT_NOTHING;
        return; /* the pointer only moved: nothing to draw */
    }
    show_it_all();
}

/* The pointer is the menu bar's first; what it leaves is the window's. */
static void on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (app.buttons & 1u) == 0;
    struct ui_menu_result m = ui_menu_pointer(&app.menu, ev->x, ev->y, ev->buttons);
    const struct binding *b = bound(menu_actions, COUNT(menu_actions), m.chosen);
    app.buttons = ev->buttons;
    if (m.chosen != 0 && b != NULL) {
        b->act(b->index);
    }
    if (m.taken || m.changed) {
        app.held.part = LAYOUT_NOTHING;
        show_it_all();
    } else {
        on_the_window(ev, pressed);
    }
}

static void on_key(uint32_t keysym) {
    const struct binding *b = bound(keys, COUNT(keys), keysym);
    if (b != NULL && !ui_menu_is_open(&app.menu)) {
        b->act(b->index);
        show_it_all();
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY && ev->down != 0) {
        on_key(ev->keysym);
    } else if (ev->kind == EV_LOOK) {
        show_it_all();
    }
}

/* ── what happens by itself ────────────────────────────────────────────── */

/* A track that ended goes on to the next; one that could not be played
 * stops with its reason at the window's foot. True when either happened. */
static bool follow_the_track(void) {
    enum player_state was = app.now.state;
    player_now(&app.now);
    if (app.now.failed) {
        snprintf(app.note, sizeof app.note, "%.60s: %.60s", app.now.title, app.now.problem);
        player_stop();
    } else if (app.now.ended) {
        play_next(0);
    }
    return app.now.failed || app.now.ended || was != app.now.state;
}

/* An answer about a file's length put in the list, and the next file asked about. True when the list changed. */
static bool follow_the_measuring(void) {
    char path[PLAYLIST_PATH];
    int64_t ms = 0;
    bool answered = measure_answer(path, &ms);
    int32_t next;
    if (answered) {
        playlist_set_duration(&app.list, path, ms);
    }
    next = playlist_first_unmeasured(&app.list);
    if (next != PLAYLIST_NONE) {
        (void)measure_ask(app.list.entry[next].path);
    }
    return answered;
}

/* The spectrum of the moment heard; with nothing heard the bars sink. */
static void follow_the_spectrum(void) {
    if (app.now.state == PLAYER_PLAYING && player_spectrum(app.bands)) {
        return;
    }
    for (uint32_t b = 0; b < PLAYER_BANDS; b++) {
        app.bands[b] *= 0.8f;
    }
}

/* The settings written when they changed and nothing is being dragged. */
static void keep_the_settings(void) {
    if (app.conf_changed && app.held.part == LAYOUT_NOTHING) {
        app.conf_changed = false;
        if (!store_save_conf(&app.conf)) {
            snprintf(app.note, sizeof app.note, "The settings could not be kept: %.60s", strerror(errno));
        }
    }
}

/* Between events: the track, the lengths, the settings; the whole window
 * when any of them changed it, else the moving part thirty times a second
 * (not under an open menu, whose list lies over it). */
static void move_on(int64_t *drawn_ms) {
    bool changed = follow_the_track();
    changed = follow_the_measuring() || changed;
    keep_the_settings();
    if (changed) {
        show_it_all();
    } else if (milliseconds() - *drawn_ms >= FRAME_MS && !ui_menu_is_open(&app.menu)) {
        *drawn_ms = milliseconds();
        follow_the_spectrum();
        draw_the_moment();
    }
}

static void run(void) {
    struct window_event ev;
    int64_t drawn_ms = 0;
    while (!app.closing) {
        bool measuring = playlist_first_unmeasured(&app.list) != PLAYLIST_NONE;
        int got = ui_next_event(&app.ui, &ev, measuring ? MEASURING_MS : FRAME_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        move_on(&drawn_ms);
    }
}

/* ── starting ──────────────────────────────────────────────────────────── */

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (app.font_bytes = malloc((size_t)n)) != NULL &&
              fread(app.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&app.font, app.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok && canvas_font_is(&app.font, path);
}

/* The font and the window; false, with the reason said, without either. */
static bool open_the_window(void) {
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-music: no font\n");
        return false;
    }
    if (ui_connect(&app.ui) != 0 || ui_window_open(&app.ui, &app.win, LAYOUT_W, LAYOUT_H, "Music") != 0) {
        fprintf(stderr, "rio-music: %s\n", strerror(errno));
        return false;
    }
    name_the_presets();
    ui_menu_init(&app.menu, &app.font, UI_CONTENT_TOP, titles, 3);
    return true;
}

/* The files and playlists named when it was started, into the list; the first is played. */
static void take_the_files(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        (void)add_a_path(argv[i]);
    }
    if (app.list.count != 0) {
        play_entry(0);
    }
}

/* True when the arguments only asked what this is: said, and nothing more is done. */
static bool only_asked(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "-version") == 0) {
        printf("rio-music %s.%ld\n", RIO_VERSION, (long)RIO_BUILD);
        return true;
    }
    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "-help") == 0)) {
        printf("usage: rio-music [-version] [files or .m3u playlists...]\n");
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    if (only_asked(argc, argv)) {
        return 0;
    }
    if (!open_the_window()) {
        return 1;
    }
    playlist_init(&app.list, (uint32_t)time(NULL) ^ (uint32_t)getpid());
    store_load_conf(&app.conf);
    player_init(&app.conf.eq, app.conf.volume);
    (void)measure_start();
    take_the_files(argc, argv);
    show_it_all();
    run();
    player_stop();
    measure_close();
    app.held.part = LAYOUT_NOTHING;
    keep_the_settings();
    playlist_clear(&app.list);
    ui_window_close(&app.ui, &app.win);
    ui_disconnect(&app.ui);
    return 0;
}
