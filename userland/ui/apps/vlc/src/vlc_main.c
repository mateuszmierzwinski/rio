/* rio-vlc — VLC on RIO's desktop (plan E4.14): VLC's own engine (libvlc:
 * its readers, its decoders through FFmpeg, its sound through libpulse onto
 * soundd) under a window and a bar of ours (libui, controls.h).
 *
 *   rio-vlc <file> [VLC's own options, as its command line takes them]
 *
 * VLC decodes each picture into memory of ours, already scaled to the
 * window; it is copied into the window when VLC says it is due. Three
 * threads meet here: VLC's for pictures, ours for the window's events, and
 * `lock` keeps the window's pixels and requests to one of them at a time.
 * Only our thread resizes the window (libui waits for the desktop's answer
 * on the events it reads): VLC's thread says what size it wants. */
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vlc/vlc.h>

#include "controls.h"
#include "look.h"
#include "ui.h"

#define MOST_W 960 /* the largest picture a window is opened for */
#define MOST_H 540
#define START_W 480 /* the window before a film has said its size, and a song's */
#define START_H 120
#define MARGIN 12   /* the window's glass around the picture: every window's content keeps off its borders (Matt, 2026-12-27) */
#define PICTURE_TOP (UI_CONTENT_TOP + MARGIN)
#define STEP_MS 10000 /* what Left and Right move by */
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_ESCAPE 0xff1bu

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    pthread_mutex_t lock;       /* the window's pixels and requests; picture, wanted, frame */
    struct canvas_rect picture; /* the picture's size in the window now (w, h) */
    struct canvas_rect wanted;  /* the size VLC's thread asked for: ours makes the window that size */
    uint32_t *frame;            /* what VLC decodes into: wanted.w x wanted.h */
    libvlc_instance_t *vlc;
    libvlc_media_player_t *film;
    struct controls bar;
    enum controls_part held; /* the part the button went down on */
    uint32_t buttons;
    const char *name;
    bool shown; /* a picture has been shown: the place for it is no longer the name's */
    bool closed;
} p = {.lock = PTHREAD_MUTEX_INITIALIZER};

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (p.font_bytes = malloc((size_t)n)) != NULL &&
              fread(p.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&p.font, p.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

static int32_t bar_top(void) {
    return PICTURE_TOP + p.picture.h;
}

/* Where the picture is in the window. */
static struct canvas_rect picture_at(void) {
    return (struct canvas_rect){MARGIN, PICTURE_TOP, p.picture.w, p.picture.h};
}

static bool in_rect(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The bar drawn again and told to the desktop. Called with the lock. */
static void show_bar(void) {
    p.bar.width = p.win.canvas.width;
    controls_draw(&p.win.canvas, bar_top(), &p.font, &p.bar);
    ui_damage(&p.ui, &p.win, (struct canvas_rect){0, bar_top(), p.win.canvas.width, CONTROLS_BAR});
}

/* Where the picture goes while there is none (a song, a film not yet begun): the file's name on the glass. */
static void show_name(void) {
    struct canvas_rect at = {0, UI_CONTENT_TOP, p.win.canvas.width, MARGIN + p.picture.h};
    canvas_fill(&p.win.canvas, at, UI_PAPER);
    (void)canvas_text(&p.win.canvas, &p.font, MARGIN + 8, PICTURE_TOP + p.picture.h / 2 + 6, 17.0f, p.name, look_ink());
    ui_damage(&p.ui, &p.win, at);
}

/* ── VLC's thread: pictures ─────────────────────────────────────────────── */

/* VLC says the film's size: it decodes into memory of the size that fits a window, and our thread is told. */
static unsigned picture_format(void **opaque, char *chroma, unsigned *width, unsigned *height, unsigned *pitches,
                               unsigned *lines) {
    struct canvas_rect fit = controls_fit((int32_t)*width, (int32_t)*height, MOST_W, MOST_H);
    uint32_t *frame = calloc((size_t)fit.w * (size_t)fit.h, sizeof *frame);
    (void)opaque;
    if (frame == NULL) {
        return 0;
    }
    pthread_mutex_lock(&p.lock);
    free(p.frame);
    p.frame = frame, p.wanted = fit;
    pthread_mutex_unlock(&p.lock);
    memcpy(chroma, "BGRA", 4);
    *width = (unsigned)fit.w, *height = (unsigned)fit.h;
    pitches[0] = (unsigned)fit.w * 4u, lines[0] = (unsigned)fit.h;
    return 1;
}

static void *picture_lock(void *opaque, void **planes) {
    (void)opaque;
    planes[0] = p.frame;
    return NULL;
}

/* The decoded picture is due: into the window, opaque, once the window is the size it was decoded for. */
static void picture_display(void *opaque, void *picture) {
    (void)opaque, (void)picture;
    pthread_mutex_lock(&p.lock);
    if (p.frame != NULL && p.picture.w == p.wanted.w && p.picture.h == p.wanted.h &&
        p.win.canvas.width >= p.picture.w + 2 * MARGIN) {
        for (int32_t y = 0; y < p.picture.h; y++) {
            uint32_t *to = p.win.canvas.px + (size_t)(PICTURE_TOP + y) * (size_t)p.win.canvas.stride + MARGIN;
            const uint32_t *from = p.frame + (size_t)y * (size_t)p.picture.w;
            for (int32_t x = 0; x < p.picture.w; x++) {
                to[x] = from[x] | 0xff000000u;
            }
        }
        p.shown = true;
        ui_damage(&p.ui, &p.win, picture_at());
    }
    pthread_mutex_unlock(&p.lock);
}

/* ── our thread: the window ─────────────────────────────────────────────── */

/* The window made the size VLC's thread asked for. Called with the lock. */
static void follow_the_size(void) {
    if (p.wanted.w == p.picture.w && p.wanted.h == p.picture.h) {
        return;
    }
    if (ui_window_resize(&p.ui, &p.win, p.wanted.w + 2 * MARGIN, PICTURE_TOP + p.wanted.h + CONTROLS_BAR) != 0) {
        fprintf(stderr, "rio-vlc: the window would not be %dx%d\n", p.wanted.w, p.wanted.h);
        p.wanted = p.picture;
        return;
    }
    p.picture = p.wanted;
    canvas_fill(&p.win.canvas, (struct canvas_rect){0, 0, p.win.canvas.width, p.win.canvas.height}, UI_PAPER);
    canvas_fill(&p.win.canvas, picture_at(), canvas_rgba(0, 0, 0, 255));
    ui_damage(&p.ui, &p.win, (struct canvas_rect){0, 0, p.win.canvas.width, p.win.canvas.height});
    show_bar();
}

/* What the bar shows is asked of VLC; the bar is drawn again when it differs by a quarter second or at all otherwise. */
static void follow_the_film(void) {
    struct controls was = p.bar;
    p.bar.time_ms = libvlc_media_player_get_time(p.film) / 250 * 250;
    p.bar.length_ms = libvlc_media_player_get_length(p.film);
    p.bar.playing = libvlc_media_player_is_playing(p.film) != 0;
    if (libvlc_audio_get_volume(p.film) >= 0 && libvlc_audio_get_volume(p.film) != p.bar.volume) {
        (void)libvlc_audio_set_volume(p.film, p.bar.volume);
    }
    pthread_mutex_lock(&p.lock);
    follow_the_size();
    if (memcmp(&was, &p.bar, sizeof was) != 0) {
        show_bar();
    }
    pthread_mutex_unlock(&p.lock);
}

/* Play, or pause; a film that ended begins again. */
static void play_or_pause(void) {
    libvlc_state_t state = libvlc_media_player_get_state(p.film);
    if (state == libvlc_Ended || state == libvlc_Stopped || state == libvlc_Error) {
        libvlc_media_player_stop(p.film);
        (void)libvlc_media_player_play(p.film);
    } else {
        libvlc_media_player_pause(p.film);
    }
}

static void set_volume(int32_t volume) {
    p.bar.volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
}

static void on_pointer(const struct window_event *ev) {
    enum controls_part part = controls_at(&p.bar, ev->x, ev->y - bar_top());
    bool held = (ev->buttons & 1u) != 0, pressed = held && (p.buttons & 1u) == 0;
    p.buttons = ev->buttons, p.bar.lit = part;
    p.held = pressed ? part : held ? p.held : CONTROLS_NOTHING;
    if (pressed && (part == CONTROLS_PLAY || in_rect(picture_at(), ev->x, ev->y))) {
        play_or_pause(); /* the button, or the picture itself */
    }
    if (held && p.held == CONTROLS_SEEK && p.bar.length_ms > 0) {
        libvlc_media_player_set_time(p.film, controls_seek_ms(&p.bar, ev->x));
    }
    if (held && p.held == CONTROLS_VOLUME) {
        set_volume(controls_volume_at(&p.bar, ev->x));
    }
}

static void on_key(uint32_t keysym) {
    switch (keysym) {
    case ' ':
        play_or_pause();
        break;
    case KEY_LEFT:
    case KEY_RIGHT:
        libvlc_media_player_set_time(p.film, libvlc_media_player_get_time(p.film) + (keysym == KEY_LEFT ? -STEP_MS : STEP_MS));
        break;
    case KEY_UP:
    case KEY_DOWN:
        set_volume(p.bar.volume + (keysym == KEY_UP ? 5 : -5));
        break;
    case KEY_ESCAPE:
    case 'q':
        p.closed = true;
        break;
    default:
        break;
    }
}

/* Events until the window is closed; between them the bar follows the film. */
static void run(void) {
    struct window_event ev;
    int got;
    while (!p.closed && (got = ui_next_event(&p.ui, &ev, 50)) >= 0) {
        if (got == 1 && ev.kind == EV_POINTER) {
            on_pointer(&ev);
        } else if (got == 1 && ev.kind == EV_KEY && ev.down) {
            on_key(ev.keysym);
        } else if (got == 1 && ev.kind == EV_CLOSE) {
            p.closed = true;
        }
        follow_the_film();
    }
}

#define OPTIONS_MAX 16

/* VLC's engine on the file, its pictures into our memory, playing. `more` are options the command line gave. */
static bool start_the_film(const char *path, int more_count, char **more) {
    /* While a processor decodes: H.264's loop filter is left out (a 1080p film runs later with it), and VLC
     * does not "hurry up" a late decoder, which skips pictures the next ones are built from and shows the
     * wreckage until a key picture comes (2026-12-27). A decoder that is late then shows fewer pictures, whole. */
    const char *options[OPTIONS_MAX] = {"--no-video-title-show", "--no-osd", "--aout=pulse", "--no-sub-autodetect-file",
                                        "--avcodec-skiploopfilter=4", "--no-avcodec-hurry-up"};
    libvlc_media_t *media;
    int n = 6;
    for (int i = 0; i < more_count && n < OPTIONS_MAX; i++) {
        options[n++] = more[i];
    }
    p.vlc = libvlc_new(n, options);
    media = p.vlc != NULL ? libvlc_media_new_path(p.vlc, path) : NULL;
    p.film = media != NULL ? libvlc_media_player_new_from_media(media) : NULL;
    if (media != NULL) {
        libvlc_media_release(media);
    }
    if (p.film == NULL) {
        return false;
    }
    libvlc_video_set_callbacks(p.film, picture_lock, NULL, picture_display, NULL);
    libvlc_video_set_format_callbacks(p.film, picture_format, NULL);
    return libvlc_media_player_play(p.film) == 0;
}

static bool open_the_window(void) {
    p.picture = p.wanted = (struct canvas_rect){0, 0, START_W, START_H};
    if (ui_connect(&p.ui) != 0 ||
        ui_window_open(&p.ui, &p.win, START_W + 2 * MARGIN, PICTURE_TOP + START_H + CONTROLS_BAR, "VLC media player") != 0) {
        return false;
    }
    p.bar.volume = 100;
    show_name();
    show_bar();
    return true;
}

int main(int argc, char **argv) {
    const char *slash = argc > 1 ? strrchr(argv[1], '/') : NULL;
    if (argc < 2 || !load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, argc < 2 ? "usage: rio-vlc <file> [VLC options]\n" : "rio-vlc: no font\n");
        return 2;
    }
    p.name = slash != NULL ? slash + 1 : argv[1];
    if (!open_the_window()) {
        perror("rio-vlc: no window");
        return 1;
    }
    if (!start_the_film(argv[1], argc - 2, argv + 2)) {
        fprintf(stderr, "rio-vlc: VLC would not play %s: %s\n", argv[1], libvlc_errmsg() != NULL ? libvlc_errmsg() : "no reason given");
    } else {
        run();
        libvlc_media_player_stop(p.film);
    }
    ui_window_close(&p.ui, &p.win);
    ui_disconnect(&p.ui);
    return 0;
}
