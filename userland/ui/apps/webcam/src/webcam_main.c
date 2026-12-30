/* rio-webcam — the camera's picture in a window (plan K10.3; Matt,
 * 2026-12-29: a native "WebCam" app so that users can view their camera's
 * picture).
 *
 * It asks /dev/video0 (kernel/usbvideo.h) what the camera offers, shows it
 * live at one of three sizes, and takes photographs: a press on "Take
 * picture" has the camera send its largest JPEG, which is saved as it came
 * into ~/Pictures. A camera pulled out says so in the window; one plugged
 * in is found again within a second.
 *
 *   rio-webcam [<width>x<height>]     the size to begin at, when the camera has it
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "canvas.h"
#include "effects.h"
#include "frame.h"
#include "look.h"
#include "picture.h"
#include "text.h"
#include "ui.h"

#define VIDEO_LIST 0xc2847601u
#define VIDEO_SETUP 0xc0147602u
#define VIDEO_START 0x00007603u
#define VIDEO_STOP 0x00007604u
#define VIDEO_MODES 40u
#define DEVICE "/dev/video0"
#define PHOTOS "/root/Pictures"

#define VIEW_W 640
#define VIEW_H 480
#define BAR_H 52
#define BUTTON_H 30
#define SIZE_X 12
#define SIZE_W 150
#define PHOTO_W 130
#define SETTLE_PICTURES 8 /* pictures let go by before a photograph: the camera's exposure settles */

struct video_list {
    uint32_t count;
    struct frame_mode mode[VIDEO_MODES];
};

struct video_setup {
    uint32_t format, width, height, fps, max_bytes;
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    int fd;                 /* the camera, -1 while there is none */
    struct video_list offered;
    struct frame_mode choice[FRAME_CHOICES];
    uint32_t choices, chosen;
    struct video_setup running; /* max_bytes 0: not started */
    uint8_t *bytes;         /* a picture as read */
    struct canvas shown;    /* the last picture as pixels */
    uint32_t shown_room;    /* pixels `shown.px` has room for when the program made it */
    uint32_t pictures;      /* this second */
    uint32_t rate;          /* pictures in the second before */
    char note[96];          /* what the bar says: a photograph's name, or what is wrong */
    uint32_t buttons;       /* the pointer's, at the last event */
} s = {.fd = -1};

/* ── the camera ────────────────────────────────────────────────────────── */

static void close_the_camera(void) {
    if (s.fd >= 0) {
        close(s.fd);
    }
    s.fd = -1;
    s.running.max_bytes = 0;
}

/* The camera started at `m`; false, with the bar saying why, when it would not. */
static bool start_at(const struct frame_mode *m) {
    struct video_setup setup = {.format = m->format, .width = m->width, .height = m->height, .fps = 30};
    (void)ioctl(s.fd, VIDEO_STOP, 0);
    s.running.max_bytes = 0;
    if (ioctl(s.fd, VIDEO_SETUP, &setup) != 0 || ioctl(s.fd, VIDEO_START, 0) != 0) {
        snprintf(s.note, sizeof s.note, "The camera would not start: %s", strerror(errno));
        return false;
    }
    free(s.bytes);
    s.bytes = malloc(setup.max_bytes);
    s.running = s.bytes != NULL ? setup : (struct video_setup){0};
    return s.bytes != NULL;
}

static uint32_t wanted_w, wanted_h; /* the size named when the program was started, if any */

/* The camera opened and asked what it offers; started at the size chosen. */
static void find_the_camera(void) {
    s.fd = open(DEVICE, O_RDWR | O_CLOEXEC);
    if (s.fd < 0 || ioctl(s.fd, VIDEO_LIST, &s.offered) != 0) {
        snprintf(s.note, sizeof s.note, errno == EBUSY ? "Another program is using the camera." : "No camera is plugged in.");
        close_the_camera();
        return;
    }
    s.choices = frame_choices(s.offered.mode, s.offered.count, s.choice);
    for (uint32_t i = 0; i < s.choices && wanted_w != 0; i++) {
        s.chosen = s.choice[i].width == wanted_w && s.choice[i].height == wanted_h ? i : s.chosen;
    }
    wanted_w = 0; /* asked for once, at the start */
    s.chosen = s.chosen < s.choices ? s.chosen : 0;
    s.note[0] = '\0';
    if (s.choices == 0 || !start_at(&s.choice[s.chosen])) {
        close_the_camera();
    }
}

/* Room for `w` x `h` pixels in `shown`, made when what is there is too small. */
static bool room_for(uint32_t w, uint32_t h) {
    if (s.shown_room < w * h) {
        free(s.shown.px);
        s.shown.px = malloc((size_t)w * h * 4u);
        s.shown_room = s.shown.px != NULL ? w * h : 0;
    }
    s.shown.width = s.shown.stride = (int32_t)w;
    s.shown.height = (int32_t)h;
    return s.shown.px != NULL;
}

/* ── the chip's JPEG unit (/dev/jpeg-decoder, plan K10.12) ─────────────── */

static struct canvas_rect view_space(void);

#define JPEG_DEVICE "/dev/jpeg-decoder"
#define JPEG_DECODER_INFO 0x80204a01u
#define JPEG_DECODER_SCALE 0x40044a02u

struct jpeg_decoder_info {
    uint32_t width, height, rows, luma_stride, chroma_stride, luma_bytes, chroma_bytes, sampling;
};

static int jpeg_unit = -2;  /* the device; -2 not looked for yet, -1 there is none (or another program has it) */
static uint8_t *planes;     /* a picture as the unit gives it: luma, then Cb and Cr side by side */
static uint32_t planes_room;
static bool by_the_unit;    /* the picture shown was decoded by it: said in the bar */

/* The picture the unit just decoded, read whole into `planes`. */
static bool read_the_planes(uint32_t all) {
    if (planes_room < all) {
        free(planes);
        planes = malloc(all);
        planes_room = planes != NULL ? all : 0;
    }
    for (uint32_t got = 0; planes != NULL && got < all;) {
        long r = read(jpeg_unit, planes + got, all - got);
        if (r <= 0) {
            return false;
        }
        got += (uint32_t)r;
    }
    return planes != NULL;
}

/* The unit told to scale its pictures down itself as far as the window
 * allows: what it then writes, what is read from it and what is made pixels
 * are all that much smaller. Told again only when the answer changes. */
static void scale_by_the_unit(struct canvas_rect space) {
    static uint32_t told = UINT32_MAX;
    uint32_t halvings = frame_halvings_for(s.running.width, s.running.height, (uint32_t)space.w, (uint32_t)space.h);
    if (halvings != told && ioctl(jpeg_unit, JPEG_DECODER_SCALE, &halvings) == 0) {
        told = halvings;
    }
}

/* The JPEG just read decoded by the unit, scaled by it as far as the window
 * allows, and made pixels at exactly the size the window shows: a 1080p
 * picture costs the conversion of a 640 x 360 one and no scaling pass.
 * False when there is no unit or it would not: the processor decodes then. */
static bool decode_by_the_unit(long n) {
    static const uint32_t across[] = {0, 0, 2, 2, 1}, down[] = {0, 0, 2, 1, 1}; /* by the unit's word for the sampling */
    struct jpeg_decoder_info info;
    struct canvas_rect to = frame_fit((int32_t)s.running.width, (int32_t)s.running.height, view_space()); /* where it is shown */
    uint32_t w, h;
    jpeg_unit = jpeg_unit == -2 ? open(JPEG_DEVICE, O_RDWR | O_CLOEXEC) : jpeg_unit;
    if (jpeg_unit >= 0) {
        scale_by_the_unit(to);
    }
    if (jpeg_unit < 0 || write(jpeg_unit, s.bytes, (size_t)n) != n || ioctl(jpeg_unit, JPEG_DECODER_INFO, &info) != 0 ||
        info.sampling > 4u || !read_the_planes(info.luma_bytes + info.chroma_bytes)) {
        return false;
    }
    w = (uint32_t)to.w < info.width ? (uint32_t)to.w : info.width, h = (uint32_t)to.h < info.height ? (uint32_t)to.h : info.height;
    return room_for(w, h) && frame_from_planes(&(struct frame_planes){planes, planes + info.luma_bytes, info.width, info.height,
                                                                      info.luma_stride, info.chroma_stride, across[info.sampling],
                                                                      down[info.sampling]},
                                               w, h, s.shown.px);
}

/* The picture just read made pixels: YUYV converted, a JPEG decoded (by the chip's JPEG unit where it will, else by a processor). */
static bool make_pixels(long n) {
    struct canvas decoded = {0};
    if (s.running.format == FRAME_YUY2) {
        return room_for(s.running.width, s.running.height) &&
               frame_from_yuy2(s.bytes, (size_t)n, s.running.width, s.running.height, s.shown.px);
    }
    by_the_unit = decode_by_the_unit(n);
    if (by_the_unit) {
        return true;
    }
    if (picture_decode(s.bytes, (size_t)n, &decoded) != 0) {
        return false;
    }
    if (s.shown_room != 0) {
        free(s.shown.px);
    }
    s.shown = decoded;
    s.shown_room = (uint32_t)(decoded.width * decoded.height);
    return true;
}

/* One picture read when one is ready: true when there are new pixels. A
 * camera that went away closes, to be looked for again. */
static bool take_a_picture(void) {
    struct pollfd p = {.fd = s.fd, .events = POLLIN};
    long n;
    if (s.fd < 0 || s.running.max_bytes == 0 || poll(&p, 1, 0) != 1) {
        return false;
    }
    n = read(s.fd, s.bytes, s.running.max_bytes);
    if (n <= 0) {
        snprintf(s.note, sizeof s.note, "The camera was unplugged.");
        close_the_camera();
        return true;
    }
    s.pictures++;
    return make_pixels(n);
}

/* ── photographs ───────────────────────────────────────────────────────── */

/* `n` bytes written as a new file in the pictures folder; its name in the bar. */
static void save_the_photo(const uint8_t *jpeg, long n) {
    char name[FRAME_NAME], path[160];
    time_t now = time(NULL);
    struct tm when;
    FILE *f;
    localtime_r(&now, &when);
    frame_photo_name(&when, name);
    (void)mkdir(PHOTOS, 0755);
    snprintf(path, sizeof path, "%s/%s", PHOTOS, name);
    f = fopen(path, "wbx");
    if (f == NULL || fwrite(jpeg, 1, (size_t)n, f) != (size_t)n) {
        snprintf(s.note, sizeof s.note, "The photograph was not saved: %s", strerror(errno));
    } else {
        snprintf(s.note, sizeof s.note, "Saved %s in Pictures", name);
    }
    if (f != NULL) {
        fclose(f);
    }
}

/* The camera's largest JPEG, taken after a few pictures have gone by, and saved; then the live size again. */
static void take_a_photo(void) {
    struct frame_mode largest;
    long n = 0;
    if (s.fd < 0 || !frame_largest_jpeg(s.offered.mode, s.offered.count, &largest) || !start_at(&largest)) {
        return;
    }
    for (int i = 0; i < SETTLE_PICTURES && n >= 0; i++) {
        struct pollfd p = {.fd = s.fd, .events = POLLIN};
        n = poll(&p, 1, 2000) == 1 ? read(s.fd, s.bytes, s.running.max_bytes) : -1;
    }
    if (n > 0) {
        save_the_photo(s.bytes, n);
    } else {
        snprintf(s.note, sizeof s.note, "The camera gave no picture.");
    }
    (void)start_at(&s.choice[s.chosen]);
}

/* ── the window ────────────────────────────────────────────────────────── */

static struct canvas_rect view_space(void) {
    return (struct canvas_rect){0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height - UI_CONTENT_TOP - BAR_H};
}

static struct canvas_rect size_button(void) {
    return (struct canvas_rect){SIZE_X, s.win.canvas.height - BAR_H + (BAR_H - BUTTON_H) / 2, SIZE_W, BUTTON_H};
}

static struct canvas_rect photo_button(void) {
    struct canvas_rect b = size_button();
    return (struct canvas_rect){b.x + b.w + 10, b.y, PHOTO_W, BUTTON_H};
}

static void draw_button(struct canvas_rect b, const char *label) {
    canvas_round_rect(&s.win.canvas, b, 8, look_field(200));
    (void)canvas_text(&s.win.canvas, &s.font, b.x + (b.w - canvas_text_width(&s.font, 14.0f, label)) / 2, b.y + 20, 14.0f,
                      label, look_ink());
}

/* The bar under the picture: the size, the photograph button, and what there is to say. */
static void draw_the_bar(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect bar = {0, c->height - BAR_H, c->width, BAR_H}, photo = photo_button();
    char label[48], said[112];
    canvas_fill(c, bar, UI_PAPER);
    if (s.choices != 0) {
        snprintf(label, sizeof label, "%u x %u", s.choice[s.chosen].width, s.choice[s.chosen].height);
        draw_button(size_button(), label);
        draw_button(photo, "Take picture");
    }
    snprintf(said, sizeof said, "%s", s.note);
    if (s.note[0] == '\0' && s.fd >= 0) {
        snprintf(said, sizeof said, "%u pictures a second%s", s.rate, by_the_unit && s.running.format != FRAME_YUY2 ? ", JPEG unit" : "");
    }
    (void)canvas_text(c, &s.font, photo.x + photo.w + 16, photo.y + 20, 13.0f, said, look_grey());
    ui_damage(&s.ui, &s.win, bar);
}

/* The picture at the size it is shown, made away from the window: the
 * window's pixels are what the desktop composes from at any moment, and a
 * picture scaled straight into them (after a fill of black, as this did) was
 * seen half made, as dashes of the picture before and of black, whenever the
 * desktop composed for something else meanwhile (Matt, 2026-12-29). */
static struct canvas staged;
static uint32_t staged_room;

static bool stage_room(int32_t w, int32_t h) {
    if (staged_room < (uint32_t)(w * h)) {
        free(staged.px);
        staged.px = malloc((size_t)w * (size_t)h * 4u);
        staged_room = staged.px != NULL ? (uint32_t)(w * h) : 0;
    }
    staged.width = staged.stride = w;
    staged.height = h;
    return staged.px != NULL;
}

/* Black where the picture does not reach in its space: beside it or above and below it. */
static void fill_around(struct canvas_rect space, struct canvas_rect to) {
    struct canvas *c = &s.win.canvas;
    canvas_color black = canvas_rgba(0, 0, 0, 255);
    canvas_fill(c, (struct canvas_rect){space.x, space.y, space.w, to.y - space.y}, black);
    canvas_fill(c, (struct canvas_rect){space.x, to.y + to.h, space.w, space.y + space.h - to.y - to.h}, black);
    canvas_fill(c, (struct canvas_rect){space.x, to.y, to.x - space.x, to.h}, black);
    canvas_fill(c, (struct canvas_rect){to.x + to.w, to.y, space.x + space.w - to.x - to.w, to.h}, black);
}

/* The picture, fitted into its space: scaled away from the window, then put
 * into it row by row in one pass. Black alone with no camera. */
static void draw_the_picture(void) {
    struct canvas_rect space = view_space(), to = frame_fit(s.shown.width, s.shown.height, space);
    struct canvas *c = &s.win.canvas;
    const struct canvas *from;
    bool as_it_is = s.shown.width == to.w && s.shown.height == to.h;
    if (s.fd < 0 || s.shown.px == NULL || to.w <= 0 || (!as_it_is && !stage_room(to.w, to.h))) {
        canvas_fill(c, space, canvas_rgba(0, 0, 0, 255));
        ui_damage(&s.ui, &s.win, space);
        return;
    }
    if (!as_it_is) { /* a picture already the size it is shown at (the JPEG unit's are made so) needs no scaling pass */
        canvas_scale(&staged, (struct canvas_rect){0, 0, to.w, to.h}, &s.shown, (struct canvas_rect){0, 0, s.shown.width, s.shown.height});
    }
    from = as_it_is ? &s.shown : &staged;
    fill_around(space, to);
    for (int32_t y = 0; y < to.h; y++) {
        memcpy(c->px + (size_t)(to.y + y) * (size_t)c->stride + (size_t)to.x, from->px + (size_t)y * (size_t)from->stride, (size_t)to.w * 4u);
    }
    ui_damage(&s.ui, &s.win, space);
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* A press: the size button goes to the next size, the other takes a photograph. */
static void on_press(int32_t x, int32_t y) {
    if (s.choices != 0 && inside(size_button(), x, y)) {
        s.chosen = (s.chosen + 1u) % s.choices;
        s.note[0] = '\0';
        if (s.fd >= 0 && !start_at(&s.choice[s.chosen])) {
            close_the_camera();
        }
    } else if (s.choices != 0 && inside(photo_button(), x, y)) {
        take_a_photo();
    }
    draw_the_bar();
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        if ((ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0) {
            on_press(ev->x, ev->y);
        }
        s.buttons = ev->buttons;
    } else if (ev->kind == EV_LOOK) {
        draw_the_picture();
        draw_the_bar();
    }
}

/* Once a second: the rate shown, and a camera looked for when there is none. */
static void each_second(void) {
    s.rate = s.pictures;
    s.pictures = 0;
    if (s.fd < 0) {
        find_the_camera();
        draw_the_picture();
    }
    draw_the_bar();
}

static void run(void) {
    struct window_event ev;
    time_t second = time(NULL);
    for (;;) {
        int got = ui_next_event(&s.ui, &ev, s.fd >= 0 ? 5 : 250);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (take_a_picture()) {
            draw_the_picture();
        }
        if (time(NULL) != second) {
            second = time(NULL);
            each_second();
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
    if (argc > 1 && sscanf(argv[1], "%ux%u", &wanted_w, &wanted_h) != 2) {
        fprintf(stderr, "usage: rio-webcam [<width>x<height>]\n");
        return 2;
    }
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-webcam: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, VIEW_W, UI_CONTENT_TOP + VIEW_H + BAR_H, "WebCam") != 0) {
        fprintf(stderr, "rio-webcam: %s\n", strerror(errno));
        return 1;
    }
    find_the_camera();
    draw_the_picture();
    draw_the_bar();
    run();
    close_the_camera();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
