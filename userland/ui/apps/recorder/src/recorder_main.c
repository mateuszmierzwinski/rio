/* rio-recorder — Sound Recorder (plan E5.12; Matt, 2026-12-29: an "audio
 * recording and playing app with spectrum analyzer ... similar to original
 * Windows 98 audio recorder but more modern", so that recording and playing
 * can be tried by hand).
 *
 * Record takes sound from a microphone (/dev/mic<n>, the one chosen in
 * System Settings unless another is picked here), Play sends it to the sound
 * server, and Save writes it as a WAV file into ~/Music. While either runs
 * the window shows the spectrum of the moment. A WAV file named when it is
 * started is opened for playing.
 *
 *   rio-recorder [file.wav]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "canvas.h"
#include "effects.h"
#include "look.h"
#include "soundapply.h"
#include "stream_client.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "usbin.h"
#include "wave.h"

#define PCM_SETUP 0x40107001u
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define PERIODS 8u
#define PERIOD_MS 10u
#define MUSIC "/root/Music"
#define LONGEST_SECONDS 600u /* ten minutes: 115 MiB at 48 kHz */
#define GROW_FRAMES (1u << 20)

#define WIN_W 560
#define PAD 12
#define SPECTRUM_H 200
#define STRIP_H 60 /* the clock and its line, and under them what there is to say */
#define BAR_H 54
#define BUTTON_W 84
#define BUTTON_H 30
#define SEGMENT_H 5 /* a bar's lights: 4 pixels and a gap */
#define FRAME_MS 33
#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define CHOOSER "/usr/bin/rio-files"

enum mode { IDLE, RECORDING, PLAYING };
enum button { RECORD, STOP, PLAY, SAVE, BUTTONS };

struct pcm_setup {
    uint32_t rate, period_frames, periods, frame_bytes;
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    enum mode mode;
    int16_t *sound;           /* what was recorded or opened */
    struct wave_format shape; /* its rate and channels; `frames` of it are there */
    uint32_t room;            /* frames `sound` has room for */
    struct usbin inputs[USBIN_MAX];
    uint32_t input_count, input;
    int mic;                  /* the microphone while recording, else -1 */
    struct pcm_setup setup;
    const int16_t *ring;
    uint64_t taken;           /* periods copied out of the ring */
    struct stream_client out; /* the sound server's stream while playing */
    uint32_t written;         /* frames given to it */
    float bands[WAVE_BANDS], peaks[WAVE_BANDS];
    struct canvas staged;     /* the spectrum's picture, made away from the window */
    char note[96];
    uint32_t buttons;         /* the pointer's, at the last event */
    struct ui_menu menu;
} s = {.mic = -1};

static const char *const labels[BUTTONS] = {"Record", "Stop", "Play", "Save"};

/* The menu bar is the window library's (ui_menu, as Task Manager's and the
 * Terminal's). An item's id says what it is: one of File's, or a device by
 * its place in the list. */
enum { ID_NEW = 1, ID_OPEN, ID_SAVE, ID_CLOSE, ID_INPUT = 100, ID_OUTPUT = 200 };

/* **Input and Output are menus** (Matt, 2026-12-29: "selectable from menu,
 * not via button at the bottom"): the microphones and the outputs that are
 * plugged in, the chosen one checked. Their items are made again whenever
 * the devices are looked for. */
static struct ui_menu_item file_items[] = {{"New", ID_NEW, false}, {"Open...", ID_OPEN, false}, {"Save", ID_SAVE, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item input_items[USBIN_MAX], output_items[SOUNDOUT_MAX];
static struct ui_menu_title titles[] = {{"File", file_items, 4}, {"Input", input_items, 0}, {"Output", output_items, 0}};
static struct soundout outputs[SOUNDOUT_MAX];
static uint32_t output_count, output;
static bool closing; /* File, Close was chosen */

/* The Input and Output menus as the devices are now; a list with nothing in it says so with an item that does nothing. */
static void fill_the_device_menus(void) {
    output_count = soundapply_list(outputs, SOUNDOUT_MAX, &output);
    for (uint32_t i = 0; i < s.input_count; i++) {
        input_items[i] = (struct ui_menu_item){s.inputs[i].name, ID_INPUT + i, i == s.input};
    }
    for (uint32_t i = 0; i < output_count; i++) {
        output_items[i] = (struct ui_menu_item){outputs[i].name, ID_OUTPUT + i, i == output};
    }
    if (s.input_count == 0) {
        input_items[0] = (struct ui_menu_item){"No microphone is plugged in", 0, false};
    }
    titles[1].items = s.input_count != 0 ? s.input_count : 1u;
    titles[2].items = output_count;
}

/* ── the inputs ────────────────────────────────────────────────────────── */

/* A small text file read whole; false when it is not there or too long. */
static bool read_small_file(const char *path, char *text, size_t room) {
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, room - 1u, f) : 0;
    bool whole = f != NULL && feof(f);
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    return whole;
}

/* The microphones there are now; the one Settings has chosen when `fresh`, else the one picked here if it is still there. */
static void find_the_inputs(bool fresh) {
    char list[2048], choice[32];
    s.input_count = usbin_list(read_small_file(USBIN_LIST, list, sizeof list) ? list : NULL, s.inputs, USBIN_MAX);
    if (fresh) {
        s.input = usbin_chosen(s.inputs, s.input_count, read_small_file(USBIN_CHOICE, choice, sizeof choice) ? choice : NULL);
    }
    s.input = s.input < s.input_count ? s.input : 0;
}

/* ── recording ─────────────────────────────────────────────────────────── */

/* The microphone set up at the first of the usual rates it takes. */
static bool set_up_the_microphone(void) {
    static const uint32_t usual[] = {48000, 44100, 32000, 16000};
    for (uint32_t i = 0; i < sizeof usual / sizeof usual[0]; i++) {
        s.setup = (struct pcm_setup){.rate = usual[i], .period_frames = usual[i] * PERIOD_MS / 1000u, .periods = PERIODS};
        if (ioctl(s.mic, PCM_SETUP, &s.setup) == 0) {
            return true;
        }
    }
    return false;
}

static size_t ring_bytes(void) {
    return (size_t)PERIODS * s.setup.period_frames * 4u;
}

static void close_the_microphone(void) {
    if (s.mic >= 0) {
        (void)ioctl(s.mic, PCM_STOP, 0);
        if (s.ring != NULL) {
            (void)munmap((void *)s.ring, ring_bytes());
        }
        close(s.mic);
    }
    s.mic = -1, s.ring = NULL;
}

/* Recording begun on the input picked: what was there before is let go. */
static void start_recording(void) {
    find_the_inputs(false);
    if (s.input_count == 0) {
        snprintf(s.note, sizeof s.note, "No microphone is plugged in.");
        return;
    }
    s.mic = open(s.inputs[s.input].device, O_RDWR | O_CLOEXEC);
    s.ring = s.mic >= 0 && set_up_the_microphone() ? mmap(NULL, ring_bytes(), PROT_READ, MAP_SHARED, s.mic, 0) : MAP_FAILED;
    if (s.ring == MAP_FAILED) {
        s.ring = NULL;
    }
    if (s.ring == NULL || ioctl(s.mic, PCM_START, 0) != 0) {
        snprintf(s.note, sizeof s.note, errno == EBUSY ? "Another program is using the microphone." : "The microphone would not start: %s",
                 strerror(errno));
        close_the_microphone();
        return;
    }
    free(s.sound);
    s.sound = NULL, s.room = 0;
    s.shape = (struct wave_format){.rate = s.setup.rate, .channels = 2};
    s.taken = 0, s.mode = RECORDING;
    snprintf(s.note, sizeof s.note, "Recording");
}

/* Room for `more` frames after what is there; false at the longest length or with no memory. */
static bool room_for(uint32_t more) {
    uint32_t wanted = s.shape.frames + more;
    int16_t *grown;
    if (wanted <= s.room) {
        return true;
    }
    if (wanted > LONGEST_SECONDS * s.shape.rate) {
        return false;
    }
    grown = realloc(s.sound, ((size_t)s.room + GROW_FRAMES) * s.shape.channels * sizeof(int16_t));
    if (grown == NULL) {
        return false;
    }
    s.sound = grown, s.room += GROW_FRAMES;
    return true;
}

static void stop(void);

/* The periods recorded since the last look copied after what is there. The
 * read waits for the next period (10 ms). A microphone pulled out, or the
 * longest length reached, stops the recording with what there is. */
static void record_some(void) {
    uint64_t recorded = 0;
    if (read(s.mic, &recorded, sizeof recorded) != (ssize_t)sizeof recorded) {
        stop();
        snprintf(s.note, sizeof s.note, "The microphone was unplugged.");
        return;
    }
    s.taken = recorded > s.taken + PERIODS ? recorded - PERIODS : s.taken; /* it ran ahead: what was overwritten is skipped */
    for (; s.taken < recorded; s.taken++) {
        if (!room_for(s.setup.period_frames)) {
            stop();
            snprintf(s.note, sizeof s.note, "Stopped: ten minutes is the longest recording.");
            return;
        }
        memcpy(s.sound + (size_t)s.shape.frames * 2u, s.ring + (s.taken % PERIODS) * s.setup.period_frames * 2u,
               (size_t)s.setup.period_frames * 4u);
        s.shape.frames += s.setup.period_frames;
    }
}

/* ── playing ───────────────────────────────────────────────────────────── */

static void start_playing(void) {
    if (s.shape.frames == 0) {
        snprintf(s.note, sizeof s.note, "Nothing is recorded yet.");
    } else if (stream_open(&s.out, STREAMS_DEVICE, s.shape.rate, s.shape.channels, 1.0f) != 0) {
        snprintf(s.note, sizeof s.note, errno == ENOENT ? "The sound server is not running." : "The sound server would not play: %s",
                 strerror(errno));
    } else {
        s.written = 0, s.mode = PLAYING;
        snprintf(s.note, sizeof s.note, "Playing");
    }
}

/* The frame being heard now: what was given to the server less what it still holds. */
static uint32_t heard(void) {
    uint32_t queued = stream_queued(&s.out);
    return s.written > queued ? s.written - queued : 0;
}

/* More given to the server where it has room; the end when the last frame has been taken. */
static void play_some(void) {
    s.written += stream_write_some(&s.out, s.sound + (size_t)s.written * s.shape.channels, s.shape.frames - s.written);
    if (s.written >= s.shape.frames && stream_queued(&s.out) == 0) {
        stop();
    }
}

/* Whatever runs is ended: a recording keeps what it has, a playing is cut. */
static void stop(void) {
    if (s.mode == RECORDING) {
        close_the_microphone();
    } else if (s.mode == PLAYING) {
        stream_flush(&s.out);
        stream_close(&s.out);
    }
    s.mode = IDLE;
    s.note[0] = '\0';
    memset(s.bands, 0, sizeof s.bands);
}

/* ── files ─────────────────────────────────────────────────────────────── */

/* What is there written as a new WAV file in the music folder. */
static void save(void) {
    char name[WAVE_NAME], path[160];
    uint8_t header[WAVE_HEADER];
    size_t bytes = (size_t)s.shape.frames * s.shape.channels * sizeof(int16_t);
    time_t now = time(NULL);
    struct tm when;
    FILE *f;
    if (s.shape.frames == 0) {
        snprintf(s.note, sizeof s.note, "Nothing is recorded yet.");
        return;
    }
    localtime_r(&now, &when);
    wave_file_name(&when, name);
    wave_header(&s.shape, header);
    (void)mkdir(MUSIC, 0755);
    snprintf(path, sizeof path, "%s/%s", MUSIC, name);
    f = fopen(path, "wbx");
    if (f == NULL || fwrite(header, 1, sizeof header, f) != sizeof header || fwrite(s.sound, 1, bytes, f) != bytes) {
        snprintf(s.note, sizeof s.note, "Not saved: %s", strerror(errno));
    } else {
        snprintf(s.note, sizeof s.note, "Saved %s in Music", name);
    }
    if (f != NULL) {
        fclose(f);
    }
}

/* A file's bytes, whole, when it is no longer than the longest recording; `*n` of them. */
static uint8_t *whole_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    long size = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *bytes = size > 0 && size <= (long)(LONGEST_SECONDS * 192000u) + 4096 ? malloc((size_t)size) : NULL;
    *n = bytes != NULL && fseek(f, 0, SEEK_SET) == 0 ? fread(bytes, 1, (size_t)size, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return bytes;
}

/* A WAV file opened for playing: said in the window when it is not one. */
static void open_a_file(const char *path) {
    struct wave_format shape;
    size_t n = 0, at;
    uint8_t *bytes = whole_file(path, &n);
    const char *slash = strrchr(path, '/');
    at = bytes != NULL ? wave_parse(bytes, n, &shape) : 0;
    if (at == 0 || shape.frames == 0) {
        snprintf(s.note, sizeof s.note, "Not a WAV file of 16-bit sound: %.40s", slash != NULL ? slash + 1 : path);
        free(bytes);
        return;
    }
    memmove(bytes, bytes + at, (size_t)shape.frames * shape.channels * sizeof(int16_t));
    free(s.sound);
    s.sound = (int16_t *)(void *)bytes; /* malloc's: aligned for samples */
    s.shape = shape, s.room = shape.frames;
    snprintf(s.note, sizeof s.note, "%.60s", slash != NULL ? slash + 1 : path);
}

/* ── the window ────────────────────────────────────────────────────────── */

static struct canvas_rect spectrum_box(void) {
    return (struct canvas_rect){PAD, TOP + PAD, WIN_W - 2 * PAD, SPECTRUM_H};
}

static struct canvas_rect strip_box(void) {
    return (struct canvas_rect){0, TOP + PAD + SPECTRUM_H, WIN_W, STRIP_H};
}

static struct canvas_rect button_box(enum button b) {
    return (struct canvas_rect){PAD + (int32_t)b * (BUTTON_W + 8), strip_box().y + STRIP_H + (BAR_H - BUTTON_H) / 2, BUTTON_W, BUTTON_H};
}

/* The frame the spectrum is of: the newest recorded, or the one being heard. */
static uint32_t the_moment(void) {
    return s.mode == PLAYING ? heard() : s.shape.frames;
}

/* The bars of the moment, and each bar's cap sinking slowly from where the bar last reached. */
static void measure(void) {
    uint32_t at = the_moment();
    if (s.mode != IDLE && at >= WAVE_WINDOW && at <= s.shape.frames) {
        wave_spectrum(s.sound + (size_t)(at - WAVE_WINDOW) * s.shape.channels, s.shape.channels, s.shape.rate, s.bands);
    }
    for (uint32_t b = 0; b < WAVE_BANDS; b++) {
        float sunk = s.peaks[b] - 0.012f;
        s.peaks[b] = s.bands[b] > sunk ? s.bands[b] : sunk > 0.0f ? sunk : 0.0f;
    }
}

/* A light's colour by how high on its bar it is: sea green at the foot to rose at the top. */
static canvas_color light(uint32_t segment, uint32_t of) {
    uint32_t t = segment * 255u / (of - 1u);
    return canvas_rgba((uint8_t)(46u + 209u * t / 255u), (uint8_t)(204u - 112u * t / 255u), (uint8_t)(180u - 32u * t / 255u), 255);
}

/* One bar on the staged picture: its lights up to its level, the unlit ones faint, its cap white. */
static void draw_a_bar(uint32_t band, int32_t x, int32_t w) {
    uint32_t lights = (uint32_t)(s.staged.height - 2 * PAD) / SEGMENT_H;
    uint32_t lit = (uint32_t)(s.bands[band] * (float)lights), cap = (uint32_t)(s.peaks[band] * (float)lights);
    for (uint32_t i = 0; i < lights; i++) {
        struct canvas_rect r = {x, s.staged.height - PAD - (int32_t)(i + 1u) * SEGMENT_H, w, SEGMENT_H - 1};
        canvas_color c = i < lit ? light(i, lights) : canvas_rgba(255, 255, 255, 14);
        canvas_fill_over(&s.staged, r, i == cap && cap != 0 ? canvas_rgba(255, 255, 255, 230) : c);
    }
}

/* The spectrum: drawn away from the window and put into it in one pass, so
 * that the desktop never composes from a half-made picture. */
static void draw_the_spectrum(void) {
    struct canvas_rect box = spectrum_box();
    struct canvas *c = &s.win.canvas;
    int32_t step = (box.w - 2 * PAD) / (int32_t)WAVE_BANDS;
    if (s.staged.px == NULL) {
        return;
    }
    canvas_fill(&s.staged, (struct canvas_rect){0, 0, box.w, box.h}, canvas_rgba(14, 17, 24, 255));
    for (uint32_t b = 0; b < WAVE_BANDS; b++) {
        draw_a_bar(b, PAD + (int32_t)b * step + (box.w - 2 * PAD - step * (int32_t)WAVE_BANDS) / 2, step - 3);
    }
    canvas_round_corners(&s.staged, 10);
    for (int32_t y = 0; y < box.h; y++) {
        memcpy(c->px + (size_t)(box.y + y) * (size_t)c->stride + (size_t)box.x, s.staged.px + (size_t)y * (size_t)s.staged.stride,
               (size_t)box.w * 4u);
    }
    ui_damage(&s.ui, &s.win, box);
}

/* The strip under the spectrum: where it is and how long, a line that fills, and what there is to say. */
static void draw_the_strip(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect strip = strip_box(), line = {PAD + 150, strip.y + 18, WIN_W - 2 * PAD - 150, 4};
    char at[WAVE_CLOCK], of[WAVE_CLOCK], clock[2 * WAVE_CLOCK + 4];
    uint32_t moment = s.mode == IDLE ? 0 : the_moment();
    canvas_fill(c, strip, UI_PAPER);
    wave_clock(moment, s.shape.rate, at);
    wave_clock(s.shape.frames, s.shape.rate, of);
    snprintf(clock, sizeof clock, "%s / %s", at, of);
    (void)canvas_text(c, &s.font, PAD, strip.y + 26, 15.0f, clock, look_ink());
    canvas_round_rect(c, line, 2, look_field(160));
    line.w = s.shape.frames != 0 ? (int32_t)((uint64_t)line.w * moment / s.shape.frames) : 0;
    canvas_round_rect(c, line, 2, canvas_rgba(46, 204, 180, 255));
    (void)canvas_text(c, &s.font, PAD, strip.y + 50, 13.0f, s.note, look_grey());
    ui_damage(&s.ui, &s.win, strip);
}

static void draw_button(struct canvas_rect b, const char *label, bool lit) {
    canvas_round_rect(&s.win.canvas, b, 8, lit ? canvas_rgba(46, 204, 180, 255) : look_field(200));
    (void)canvas_text(&s.win.canvas, &s.font, b.x + (b.w - canvas_text_width(&s.font, 14.0f, label)) / 2, b.y + 20, 14.0f,
                      label, lit ? canvas_rgba(10, 30, 28, 255) : look_ink());
}

/* The buttons, the one for what runs now lit; and the name of the microphone the Input menu has chosen. */
static void draw_the_bar(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect bar = {0, strip_box().y + STRIP_H, WIN_W, BAR_H};
    canvas_fill(c, bar, UI_PAPER);
    for (int b = RECORD; b < BUTTONS; b++) {
        draw_button(button_box((enum button)b), labels[b], (b == RECORD && s.mode == RECORDING) || (b == PLAY && s.mode == PLAYING));
    }
    (void)canvas_text(c, &s.font, button_box(SAVE).x + BUTTON_W + 18, button_box(SAVE).y + 20, 13.0f,
                      s.input_count != 0 ? s.inputs[s.input].name : "No microphone", look_grey());
    ui_damage(&s.ui, &s.win, bar);
}

/* The menu bar, and its open sheet over what is under it: drawn last. */
static void draw_the_menu(void) {
    ui_menu_draw(&s.menu, &s.win.canvas);
    ui_damage(&s.ui, &s.win, (struct canvas_rect){0, UI_CONTENT_TOP, WIN_W, s.win.canvas.height - UI_CONTENT_TOP});
}

/* The glass around the spectrum made clean: an open menu's sheet lies over
 * it too (its plate and the dark line around it), and nothing else draws
 * there, so a closed menu left its corners behind (Matt's photograph, 2026-12-29). */
static void clear_around_the_spectrum(void) {
    struct canvas_rect box = spectrum_box();
    struct canvas *c = &s.win.canvas;
    canvas_fill(c, (struct canvas_rect){0, UI_CONTENT_TOP, WIN_W, box.y - UI_CONTENT_TOP}, UI_PAPER); /* the bar's own strip too: its open title's plate */
    canvas_fill(c, (struct canvas_rect){0, box.y, box.x, box.h}, UI_PAPER);
    canvas_fill(c, (struct canvas_rect){box.x + box.w, box.y, WIN_W - box.x - box.w, box.h}, UI_PAPER);
}

static void draw_everything(void) {
    clear_around_the_spectrum();
    draw_the_spectrum();
    draw_the_strip();
    draw_the_bar();
    draw_the_menu();
}

/* **A file asked for with Files' chooser**: its one line of output is the
 * path. False when it was closed. The window waits for it and answers
 * nothing meanwhile. The chooser is run by itself, with no shell between. */
static bool ask_for_a_file(char *path, size_t room) {
    int ends[2];
    pid_t child;
    ssize_t n;
    (void)mkdir(MUSIC, 0755);
    if (pipe(ends) != 0 || (child = fork()) < 0) {
        return false;
    }
    if (child == 0) {
        (void)dup2(ends[1], STDOUT_FILENO);
        close(ends[0]), close(ends[1]);
        execl(CHOOSER, CHOOSER, "-choose", "open", MUSIC, (char *)NULL);
        _exit(127);
    }
    close(ends[1]);
    n = read(ends[0], path, room - 1u);
    close(ends[0]);
    (void)waitpid(child, NULL, 0);
    path[n > 0 ? n : 0] = '\0';
    path[strcspn(path, "\n")] = '\0';
    return path[0] == '/';
}

static void save(void);
static void open_a_file(const char *path);

/* An item of the Input or the Output menu: the microphone the next recording
 * is taken from, or the output everything plays through (the sound server's
 * own choice, as in System Settings: it starts again). */
static void choose_a_device(uint32_t id) {
    if (id >= ID_OUTPUT && id - ID_OUTPUT < output_count && id - ID_OUTPUT != output) {
        const struct soundout *o = &outputs[id - ID_OUTPUT];
        snprintf(s.note, sizeof s.note, soundapply_choose(o) ? "Playing through %.60s" : "The output could not be chosen: %.40s", o->name);
    } else if (id >= ID_INPUT && id - ID_INPUT < s.input_count) {
        s.input = id - ID_INPUT;
    }
    fill_the_device_menus();
}

/* What the menus' items do. New lets go of the sound that is there. */
static void on_menu(uint32_t id) {
    char path[512];
    stop();
    if (id == ID_NEW) {
        free(s.sound);
        s.sound = NULL, s.room = 0, s.shape.frames = 0;
    } else if (id == ID_OPEN && ask_for_a_file(path, sizeof path)) {
        open_a_file(path);
    } else if (id == ID_SAVE) {
        save();
    } else if (id == ID_CLOSE) {
        closing = true;
    } else if (id >= ID_INPUT) {
        choose_a_device(id);
    }
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* A press on a button does what it says: whatever ran before is stopped first. */
static void press_a_button(enum button b) {
    enum mode was = s.mode;
    stop();
    if (b == RECORD && was != RECORDING) {
        start_recording();
    } else if (b == PLAY && was != PLAYING) {
        start_playing();
    } else if (b == SAVE) {
        save();
    }
}

static void on_press(int32_t x, int32_t y) {
    for (int b = RECORD; b < BUTTONS; b++) {
        if (inside(button_box((enum button)b), x, y)) {
            press_a_button((enum button)b);
        }
    }
    draw_everything();
}

/* The pointer is the menu bar's first; a press it did not take is the buttons'. */
static void on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        on_menu(m.chosen);
    }
    if (m.taken || m.changed) {
        draw_everything();
    } else if (pressed) {
        on_press(ev->x, ev->y);
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_LOOK) {
        draw_everything();
    }
}

static int64_t milliseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* What runs is moved on; the picture follows it thirty times a second, and the bar when it ends by itself. */
static void move_on(int64_t *drawn) {
    enum mode was = s.mode;
    if (s.mode == RECORDING) {
        record_some();
    } else if (s.mode == PLAYING) {
        play_some();
    }
    if (milliseconds() - *drawn >= FRAME_MS && !ui_menu_is_open(&s.menu)) { /* an open sheet lies over the picture: it waits */
        *drawn = milliseconds();
        measure();
        draw_the_spectrum();
        draw_the_strip();
    }
    if (was != s.mode) {
        draw_the_bar();
    }
}

static void run(void) {
    struct window_event ev;
    int64_t drawn = 0, looked = 0;
    for (;;) {
        int got = ui_next_event(&s.ui, &ev, s.mode == RECORDING ? 1 : s.mode == PLAYING ? 10 : FRAME_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (closing) {
            return;
        }
        move_on(&drawn);
        if (s.mode == IDLE && !ui_menu_is_open(&s.menu) && milliseconds() - looked >= 1000) { /* a microphone plugged in or pulled shows within a second */
            looked = milliseconds();
            find_the_inputs(false);
            fill_the_device_menus();
            draw_the_bar();
        }
    }
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    struct canvas_rect box = spectrum_box();
    s.staged = (struct canvas){.px = malloc((size_t)box.w * (size_t)box.h * 4u), .width = box.w, .height = box.h, .stride = box.w};
    if (!load_font(font) || !canvas_font_is(&s.font, font) || s.staged.px == NULL) {
        fprintf(stderr, "rio-recorder: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 ||
        ui_window_open(&s.ui, &s.win, WIN_W, TOP + PAD + SPECTRUM_H + STRIP_H + BAR_H, "Sound Recorder") != 0) {
        fprintf(stderr, "rio-recorder: %s\n", strerror(errno));
        return 1;
    }
    s.shape = (struct wave_format){.rate = 48000, .channels = 2};
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 3);
    find_the_inputs(true);
    fill_the_device_menus();
    if (argc > 1) {
        open_a_file(argv[1]);
    }
    draw_everything();
    run();
    stop();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
