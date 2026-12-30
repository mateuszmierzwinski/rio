/* rio-vlc — VLC on RIO's desktop (plan E4.14): VLC's own engine (libvlc:
 * its readers, its clock, its sound through libpulse onto soundd) under a
 * window and a bar of ours, drawn by the GPU.
 *
 *   rio-vlc <file> [VLC's own options, as its command line takes them]
 *
 * **Pictures.** H.264 is decoded by the JH7110's video unit (VLC's module
 * plugin/rio_vpu.c): VLC is handed a stand-in for each frame (vpu_token.h),
 * keeps its time, and when it says the frame is due the renderer here
 * samples the unit's frame where it lies (tests/gpu/gl/vpugl.h: NV12 to RGB
 * in a shader) into the window's picture. Anything else FFmpeg decodes on a
 * processor into memory of ours, which is uploaded as a texture. The bar and
 * the file's name are drawn by canvas into a sheet the size of the window's
 * content and laid over the picture. The window's pictures are the GPU's
 * (displayd's REQ_SHOW): the desktop composes the same memory.
 *
 * **Threads.** VLC's picture thread only says what is due. The window's
 * event thread (rio_window's) plays, pauses, seeks. The main thread asks VLC
 * the time. One thread, the renderer, owns the GL context and the window's
 * pictures, and is woken by the others; `lock` guards what they tell it. */
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <vlc/vlc.h>

#include "controls.h"
#include "look.h"
#include "ui_menu.h"
#include "rio_window.h"
#include "vpu_token.h"
#include "vpugl.h"

#define MOST_W 960  /* the largest picture a window is opened for */
#define MOST_H 540
#define START_W 480 /* the window before a film has said its size, and a song's */
#define START_H 120
#define MARGIN 12   /* the window's glass around the picture: every window's content keeps off its borders */
#define STEP_MS 10000 /* what Left and Right move by */
#define PICTURE_TOP (UI_MENU_HEIGHT + 4) /* the picture lies under the menu bar */
/* One texture set for each frame the unit may hand out: as many as the
 * kernel's most (vpu_pictures.c, SHOWN_MAX). With 16 here and 18 frames out
 * (six the stream needs and twelve to spare), frames 16 and 17 were drawn
 * from the textures of frames 0 and 1: twice in every eighteen pictures the
 * screen showed another moment of the film (Matt, 2026-12-29). */
#define FRAMES_KEPT 24u
#define ARGB8888 0x34325241 /* DRM_FORMAT_ARGB8888 */
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_ESCAPE 0xff1bu

static struct {
    pthread_mutex_t lock; /* everything down to `frame_h`: what the other threads tell the renderer */
    pthread_cond_t wake;
    struct vpu_token token;    /* the unit's frame that is due */
    bool token_due, frame_due; /* a frame of the unit, or one a processor decoded, is to be shown */
    bool sheet_stale;          /* the bar or the name changed */
    bool closed, ready, failed;
    struct canvas_rect wanted; /* the picture's size the film asks for (w, h) */
    struct controls bar;
    struct ui_menu menu;       /* the menu bar under the title bar: the window library's, as every program's */
    uint32_t chosen;           /* a menu's item for the main thread to do, or 0 */
    enum controls_part held;
    uint32_t buttons;
    uint32_t *frame; /* a processor's picture: frame_w x frame_h, BGRA */
    int32_t frame_w, frame_h;

    /* the renderer's own */
    struct glbench gl;
    struct rio_window *window;
    GLuint target[2], sheet_texture, frame_texture, yuv, rgba, upright;
    GLint rgba_opaque;
    int drawing;
    struct canvas sheet;        /* the bar and the name, the size of the window's content */
    struct canvas_rect picture; /* the picture's size in the window now */
    bool film_shown;            /* a picture has been shown: its place is no longer the name's */
    struct {
        uint32_t serial;
        struct vpugl_frame frame[FRAMES_KEPT];
    } kept;

    struct canvas_font font;
    uint8_t *font_bytes;
    libvlc_instance_t *vlc;
    libvlc_media_player_t *film;
    const char *name;
} p = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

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

/* Said with the lock held: the renderer has something to do. */
static void wake_the_renderer(void) {
    pthread_cond_signal(&p.wake);
}

static int32_t content_w(void) {
    return p.picture.w + 2 * MARGIN;
}

static int32_t bar_top(void) {
    return PICTURE_TOP + p.picture.h;
}

static int32_t content_h(void) {
    return bar_top() + CONTROLS_BAR;
}

static void on_event(void *self, const struct rio_event *event);

/* ── VLC's thread: what is due ──────────────────────────────────────────── */

/* VLC says the film's size. The unit's stand-ins are 16x16 and say the frame's own size themselves; a processor's
 * pictures are asked for already scaled to the window. */
static unsigned picture_format(void **opaque, char *chroma, unsigned *width, unsigned *height, unsigned *pitches,
                               unsigned *lines) {
    bool stand_in = *width == VPU_TOKEN_SIDE && *height == VPU_TOKEN_SIDE;
    struct canvas_rect fit = stand_in ? (struct canvas_rect){0, 0, (int32_t)VPU_TOKEN_SIDE, (int32_t)VPU_TOKEN_SIDE}
                                      : controls_fit((int32_t)*width, (int32_t)*height, MOST_W, MOST_H);
    uint32_t *frame = calloc((size_t)fit.w * (size_t)fit.h, sizeof *frame);
    (void)opaque;
    if (frame == NULL) {
        return 0;
    }
    pthread_mutex_lock(&p.lock);
    free(p.frame);
    p.frame = frame, p.frame_w = fit.w, p.frame_h = fit.h;
    p.wanted = stand_in ? p.wanted : fit;
    pthread_mutex_unlock(&p.lock);
    memcpy(chroma, "BGRA", 4);
    *width = (unsigned)fit.w, *height = (unsigned)fit.h;
    pitches[0] = (unsigned)fit.w * 4u, lines[0] = (unsigned)fit.h;
    return 1;
}

/* VLC writes a picture between these two: the renderer does not read it meanwhile. */
static void *picture_lock(void *opaque, void **planes) {
    (void)opaque;
    pthread_mutex_lock(&p.lock);
    planes[0] = p.frame;
    return NULL;
}

static void picture_unlock(void *opaque, void *picture, void *const *planes) {
    (void)opaque, (void)picture, (void)planes;
    pthread_mutex_unlock(&p.lock);
}

/* The picture is due: a stand-in names the unit's frame (and its size makes the window's), anything else is the picture. */
static void picture_display(void *opaque, void *picture) {
    struct vpu_token token;
    (void)opaque, (void)picture;
    pthread_mutex_lock(&p.lock);
    memcpy(&token, p.frame, sizeof token);
    if (p.frame_w == (int32_t)VPU_TOKEN_SIDE && token.magic == VPU_TOKEN_MAGIC) {
        p.token = token, p.token_due = true;
        if (token.claim != NULL) {
            token.claim(token.serial, token.sequence); /* the frame is ours before VLC lets its stand-in go */
        }
        p.wanted = controls_fit((int32_t)token.width, (int32_t)token.height, MOST_W, MOST_H);
    } else {
        p.frame_due = true;
    }
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
}

/* ── the renderer: the GL context and the window's pictures ─────────────── */

static const char *rgba_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D picture; uniform float opaque; out vec4 o;\n"
    "void main() { vec4 c = texture(picture, at).bgra; o = vec4(c.rgb, max(c.a, opaque)); }\n"; /* our pixels are B, G, R, A */

/* Picture `which` of the window as a framebuffer; 0 when it cannot be. */
static GLuint window_target(int which) {
    void (*image_as_texture)(GLenum, GLeglImageOES) =
        (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    int32_t width = 0, height = 0;
    int dmabuf = rio_window_picture(p.window, which, &width, &height);
    const EGLAttrib attrs[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_LINUX_DRM_FOURCC_EXT, ARGB8888,
                               EGL_DMA_BUF_PLANE0_FD_EXT, dmabuf, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                               EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)rio_picture_row(width) * 4, EGL_NONE};
    EGLImage image = dmabuf >= 0 ? eglCreateImage(p.gl.display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs)
                                 : EGL_NO_IMAGE;
    GLuint texture, target;
    if (dmabuf >= 0) {
        close(dmabuf);
    }
    if (image == EGL_NO_IMAGE || image_as_texture == NULL) {
        return 0;
    }
    glGenTextures(1, &texture), glBindTexture(GL_TEXTURE_2D, texture);
    image_as_texture(GL_TEXTURE_2D, (GLeglImageOES)image);
    glGenFramebuffers(1, &target), glBindFramebuffer(GL_FRAMEBUFFER, target);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? target : 0;
}

static GLuint plain_texture(void) {
    GLuint t;
    glGenTextures(1, &t), glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

/* The window's two pictures as targets and a sheet of its content's size: after it is opened and after each resize. */
static bool make_the_targets(void) {
    free(p.sheet.px);
    p.sheet = (struct canvas){calloc((size_t)content_w() * (size_t)content_h(), 4), content_w(), content_h(), content_w()};
    p.target[1] = window_target(1);
    p.target[0] = window_target(0);
    p.drawing = 0;
    return p.sheet.px != NULL && p.target[0] != 0 && p.target[1] != 0;
}

/* A quad over the whole viewport whose picture's first row is at the top: the window's first row is GL's row 0. */
static void make_the_quad(void) {
    static const float corners[] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1};
    glGenBuffers(1, &p.upright), glBindBuffer(GL_ARRAY_BUFFER, p.upright);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1), glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
}

static bool make_the_programs(void) {
    GLint ok = 0;
    p.yuv = vpugl_program();
    p.rgba = glCreateProgram();
    glAttachShader(p.rgba, glbench_shader(GL_VERTEX_SHADER, vpugl_vertex_text));
    glAttachShader(p.rgba, glbench_shader(GL_FRAGMENT_SHADER, rgba_fragment_text));
    glBindAttribLocation(p.rgba, 0, "position");
    glBindAttribLocation(p.rgba, 1, "place");
    glLinkProgram(p.rgba);
    glGetProgramiv(p.rgba, GL_LINK_STATUS, &ok);
    p.rgba_opaque = glGetUniformLocation(p.rgba, "opaque");
    p.sheet_texture = plain_texture(), p.frame_texture = plain_texture();
    make_the_quad();
    return p.yuv != 0 && ok;
}

/* The context, the window, its targets. Says how it went to whoever waits for `ready`. */
static bool open_the_screen(void) {
    bool ok = glbench_open(&p.gl, START_W, START_H) == 0 && make_the_programs();
    p.picture = (struct canvas_rect){0, 0, START_W, START_H};
    if (ok) {
        rio_use_gpu();
        rio_pictures_see_through();
        p.window = rio_window_open(content_w(), content_h(), "VLC media player", on_event, NULL);
        ok = p.window != NULL && make_the_targets();
    }
    pthread_mutex_lock(&p.lock);
    p.ready = ok, p.failed = !ok, p.sheet_stale = true;
    p.wanted = p.picture;
    pthread_cond_broadcast(&p.wake);
    pthread_mutex_unlock(&p.lock);
    return ok;
}

/* The window made the size the film asks for. */
static void follow_the_size(struct canvas_rect wanted) {
    if (wanted.w == p.picture.w && wanted.h == p.picture.h) {
        return;
    }
    if (!rio_window_resize(p.window, wanted.w + 2 * MARGIN, PICTURE_TOP + wanted.h + CONTROLS_BAR)) {
        fprintf(stderr, "rio-vlc: the window would not be %dx%d\n", wanted.w, wanted.h);
        return;
    }
    p.picture = wanted;
    if (!make_the_targets()) {
        fprintf(stderr, "rio-vlc: the resized window's pictures are not the GPU's\n");
    }
}

/* The sheet drawn again (the name where no picture has been, the bar) and uploaded. The bar's state is the lock's. */
static void draw_the_sheet(void) {
    canvas_fill(&p.sheet, (struct canvas_rect){0, 0, p.sheet.width, p.sheet.height}, 0);
    pthread_mutex_lock(&p.lock);
    p.bar.width = p.sheet.width;
    controls_draw(&p.sheet, bar_top(), &p.font, &p.bar);
    if (!p.film_shown) {
        (void)canvas_text(&p.sheet, &p.font, MARGIN + 8, PICTURE_TOP + p.picture.h / 2 + 6, 17.0f, p.name, look_ink());
    }
    ui_menu_draw(&p.menu, &p.sheet); /* last: an open list lies over the picture's place */
    pthread_mutex_unlock(&p.lock);
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.sheet_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p.sheet.width, p.sheet.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.sheet.px);
}

/* A processor's picture into its texture: read under the lock VLC writes it under. */
static void upload_the_frame(void) {
    pthread_mutex_lock(&p.lock);
    if (p.frame != NULL && p.frame_w != (int32_t)VPU_TOKEN_SIDE) {
        glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.frame_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p.frame_w, p.frame_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.frame);
    }
    pthread_mutex_unlock(&p.lock);
}

/* The unit's frame as textures: made once a frame of a session, every one forgotten when another session begins. */
static const struct vpugl_frame *unit_frame(const struct vpu_token *t) {
    struct vpugl_frame *f = &p.kept.frame[t->index % FRAMES_KEPT];
    const struct vpu_frame_info info = {.index = t->index, .width = t->width, .height = t->height, .stride = t->stride};
    if (p.kept.serial != t->serial) {
        for (uint32_t i = 0; i < FRAMES_KEPT; i++) {
            vpugl_forget(p.gl.display, &p.kept.frame[i]);
        }
        p.kept.serial = t->serial;
    }
    if (f->luma == 0 && vpugl_import(p.gl.display, t->device, &info, f) != 0) {
        vpugl_forget(p.gl.display, f);
        return NULL;
    }
    return f;
}

/* The picture drawn in its place, by which kind it is: 1 the unit's, 2 a processor's, 0 none yet. */
static void draw_the_picture(int kind, const struct vpu_token *token) {
    const struct vpugl_frame *f = kind == 1 ? unit_frame(token) : NULL;
    glViewport(MARGIN, PICTURE_TOP, p.picture.w, p.picture.h);
    glDisable(GL_BLEND);
    if (f != NULL) {
        glUseProgram(p.yuv);
        vpugl_bind(f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    } else if (kind == 2) {
        glUseProgram(p.rgba);
        glUniform1f(p.rgba_opaque, 1.0f);
        glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.frame_texture);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

/* One picture of the window: clear, the film's picture, the sheet over it; shown, and the other drawn next. */
static void draw_and_show(int kind, const struct vpu_token *token) {
    static const int32_t all[4] = {0, 0, 0, 0};
    glBindFramebuffer(GL_FRAMEBUFFER, p.target[p.drawing]);
    glViewport(0, 0, content_w(), content_h());
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_the_picture(kind, token);
    glViewport(0, 0, content_w(), content_h());
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); /* the sheet's pixels are premultiplied */
    glUseProgram(p.rgba);
    glUniform1f(p.rgba_opaque, 0.0f);
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.sheet_texture);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    (void)rio_window_show(p.window, p.drawing, content_w(), content_h(), all);
    p.drawing ^= 1;
}

/* What the renderer was woken for, taken with the lock. */
struct work {
    struct vpu_token token;
    struct canvas_rect wanted;
    bool token_due, frame_due, sheet_stale, closed;
};

static struct work wait_for_work(void) {
    struct work w;
    pthread_mutex_lock(&p.lock);
    while (!p.token_due && !p.frame_due && !p.sheet_stale && !p.closed &&
           p.wanted.w == p.picture.w && p.wanted.h == p.picture.h) {
        pthread_cond_wait(&p.wake, &p.lock);
    }
    w = (struct work){p.token, p.wanted, p.token_due, p.frame_due, p.sheet_stale, p.closed};
    p.token_due = p.frame_due = p.sheet_stale = false;
    pthread_mutex_unlock(&p.lock);
    return w;
}

/* The renderer: until the window is closed, what was asked for is drawn. The last picture is kept, so that a bar
 * that changes while the film stands still is drawn over the same picture: the unit's frames before the one shown
 * go back to it, the one shown when the next is. */
static void *renderer(void *unused) {
    static struct vpu_token last;
    int kind = 0;
    (void)unused;
    if (!open_the_screen()) {
        return NULL;
    }
    for (struct work w = wait_for_work(); !w.closed; w = wait_for_work()) {
        bool resized = w.wanted.w != p.picture.w || w.wanted.h != p.picture.h;
        follow_the_size(w.wanted);
        kind = w.token_due ? 1 : w.frame_due ? 2 : kind;
        last = w.token_due ? w.token : last;
        p.film_shown = p.film_shown || kind != 0;
        if (w.frame_due) {
            upload_the_frame();
        }
        if (w.sheet_stale || resized) {
            draw_the_sheet();
        }
        if (w.token_due && w.token.displayed != NULL) {
            /* The frames before this one go back before it is drawn, not after: the unit has two to spare and
             * decodes the next picture only once it has one back, so every millisecond here is the next
             * picture's lateness. This one stays ours: the bar may be drawn over it again. */
            w.token.displayed(w.token.serial, w.token.sequence - 1u);
        }
        draw_and_show(kind, &last);
    }
    rio_window_close(p.window);
    return NULL;
}

/* ── the window's events (rio_window's thread) ──────────────────────────── */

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

static bool on_the_picture(int32_t x, int32_t y) {
    return x >= MARGIN && x < MARGIN + p.picture.w && y >= PICTURE_TOP && y < PICTURE_TOP + p.picture.h;
}

enum { ID_OPEN = 1, ID_QUIT, ID_PLAY = 10, ID_BACK, ID_FORWARD, ID_HALF, ID_NORMAL, ID_DOUBLE, ID_MUTE = 20, ID_LOUDER, ID_QUIETER };

/* VLC's own menu bar is its Qt interface's, which is not here: these are the
 * engine's doings a person asks for most, under the names VLC gives them. */
static struct ui_menu_item media_items[] = {{"Open File...", ID_OPEN, false}, {"Quit", ID_QUIT, false}};
static struct ui_menu_item playback_items[] = {{"Play / Pause", ID_PLAY, false},     {"Jump Backward", ID_BACK, false},
                                               {"Jump Forward", ID_FORWARD, false},  {"Half Speed", ID_HALF, false},
                                               {"Normal Speed", ID_NORMAL, false},   {"Double Speed", ID_DOUBLE, false}};
static struct ui_menu_item audio_items[] = {{"Mute", ID_MUTE, false}, {"Increase Volume", ID_LOUDER, false}, {"Decrease Volume", ID_QUIETER, false}};
static struct ui_menu_title titles[] = {{"Media", media_items, 2}, {"Playback", playback_items, 6}, {"Audio", audio_items, 3}};

/* Called with the lock. */
static void on_pointer(const struct rio_event *ev) {
    enum controls_part part = controls_at(&p.bar, ev->x, ev->y - bar_top());
    bool held = (ev->buttons & 1u) != 0, pressed = held && (p.buttons & 1u) == 0;
    struct ui_menu_result m = ui_menu_pointer(&p.menu, ev->x, ev->y, ev->buttons);
    p.chosen = m.chosen != 0 ? m.chosen : p.chosen; /* the main thread does it: it may wait for a chooser */
    if (m.taken || ui_menu_is_open(&p.menu)) {
        p.buttons = ev->buttons, p.bar.lit = CONTROLS_NOTHING;
        return;
    }
    p.buttons = ev->buttons, p.bar.lit = part;
    p.held = pressed ? part : held ? p.held : CONTROLS_NOTHING;
    if (pressed && (part == CONTROLS_PLAY || on_the_picture(ev->x, ev->y))) {
        play_or_pause(); /* the button, or the picture itself */
    }
    if (held && p.held == CONTROLS_SEEK && p.bar.length_ms > 0) {
        libvlc_media_player_set_time(p.film, controls_seek_ms(&p.bar, ev->x));
    }
    if (held && p.held == CONTROLS_VOLUME) {
        set_volume(controls_volume_at(&p.bar, ev->x));
    }
}

/* Called with the lock. */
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

static void on_event(void *self, const struct rio_event *event) {
    (void)self;
    pthread_mutex_lock(&p.lock);
    if (p.film != NULL && event->kind == RIO_POINTER) {
        on_pointer(event);
    } else if (p.film != NULL && event->kind == RIO_KEY && event->down) {
        on_key(event->keysym);
    } else if (event->kind == RIO_CLOSE) {
        p.closed = true;
    }
    p.sheet_stale = true;
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
}

/* ── the main thread: VLC's engine, and the bar's clock ─────────────────── */

static bool ask_for_a_film(char *path, size_t room);

/* Another film in the same player and window: asked for with Files' chooser. */
static void open_another_film(void) {
    static char asked[1024];
    libvlc_media_t *media = ask_for_a_film(asked, sizeof asked) ? libvlc_media_new_path(p.vlc, asked) : NULL;
    const char *slash = strrchr(asked, '/');
    if (media == NULL) {
        return;
    }
    libvlc_media_player_stop(p.film);
    libvlc_media_player_set_media(p.film, media);
    libvlc_media_release(media);
    pthread_mutex_lock(&p.lock);
    p.name = slash != NULL ? slash + 1 : asked;
    p.sheet_stale = true;
    pthread_mutex_unlock(&p.lock);
    (void)libvlc_media_player_play(p.film);
}

/* The Playback menu's items. */
static void do_playback(uint32_t id) {
    if (id == ID_PLAY) {
        play_or_pause();
    } else if (id == ID_BACK || id == ID_FORWARD) {
        libvlc_media_player_set_time(p.film, libvlc_media_player_get_time(p.film) + (id == ID_BACK ? -STEP_MS : STEP_MS));
    } else {
        (void)libvlc_media_player_set_rate(p.film, id == ID_HALF ? 0.5f : id == ID_DOUBLE ? 2.0f : 1.0f);
    }
}

/* The Audio menu's items. */
static void do_audio(uint32_t id) {
    if (id == ID_MUTE) {
        libvlc_audio_toggle_mute(p.film);
        return;
    }
    pthread_mutex_lock(&p.lock);
    set_volume(p.bar.volume + (id == ID_LOUDER ? 10 : -10));
    p.sheet_stale = true;
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
}

/* What a menu's item asked for, done here, on the thread that may wait. */
static void do_what_was_chosen(void) {
    uint32_t id;
    pthread_mutex_lock(&p.lock);
    id = p.chosen, p.chosen = 0;
    pthread_mutex_unlock(&p.lock);
    if (id == ID_OPEN) {
        open_another_film();
    } else if (id == ID_QUIT) {
        pthread_mutex_lock(&p.lock);
        p.closed = true;
        wake_the_renderer();
        pthread_mutex_unlock(&p.lock);
    } else if (id >= ID_MUTE) {
        do_audio(id);
    } else if (id >= ID_PLAY) {
        do_playback(id);
    }
}

/* What the bar shows is asked of VLC; the renderer is told when it differs (a quarter second, or anything else). */
static void follow_the_film(void) {
    struct controls now;
    pthread_mutex_lock(&p.lock);
    now = p.bar;
    pthread_mutex_unlock(&p.lock);
    now.time_ms = libvlc_media_player_get_time(p.film) / 250 * 250;
    now.length_ms = libvlc_media_player_get_length(p.film);
    now.playing = libvlc_media_player_is_playing(p.film) != 0;
    if (libvlc_audio_get_volume(p.film) >= 0 && libvlc_audio_get_volume(p.film) != now.volume) {
        (void)libvlc_audio_set_volume(p.film, now.volume);
    }
    pthread_mutex_lock(&p.lock);
    if (now.time_ms != p.bar.time_ms || now.length_ms != p.bar.length_ms || now.playing != p.bar.playing) {
        p.bar.time_ms = now.time_ms, p.bar.length_ms = now.length_ms, p.bar.playing = now.playing;
        p.sheet_stale = true;
        wake_the_renderer();
    }
    pthread_mutex_unlock(&p.lock);
}

#define OPTIONS_MAX 16

/* VLC's engine on the file, its pictures told to us, playing. `more` are options the command line gave. */
static bool start_the_film(const char *path, int more_count, char **more) {
    /* While a processor decodes: H.264's loop filter is left out (a 1080p film runs later with it), and VLC
     * does not "hurry up" a late decoder, which skips pictures the next ones are built from and shows the
     * wreckage until a key picture comes (2026-12-27). A decoder that is late then shows fewer pictures, whole. */
    const char *options[OPTIONS_MAX] = {"--no-video-title-show", "--no-osd", "--aout=pulse", "--no-sub-autodetect-file",
                                        "--avcodec-skiploopfilter=4", "--no-avcodec-hurry-up"};
    libvlc_media_t *media;
    libvlc_media_player_t *film;
    int n = 6;
    for (int i = 0; i < more_count && n < OPTIONS_MAX; i++) {
        options[n++] = more[i];
    }
    p.vlc = libvlc_new(n, options);
    media = p.vlc != NULL ? libvlc_media_new_path(p.vlc, path) : NULL;
    film = media != NULL ? libvlc_media_player_new_from_media(media) : NULL;
    if (media != NULL) {
        libvlc_media_release(media);
    }
    if (film == NULL) {
        return false;
    }
    libvlc_video_set_callbacks(film, picture_lock, picture_unlock, picture_display, NULL);
    libvlc_video_set_format_callbacks(film, picture_format, NULL);
    pthread_mutex_lock(&p.lock);
    p.film = film;
    pthread_mutex_unlock(&p.lock);
    return libvlc_media_player_play(film) == 0;
}

/* True once the renderer has its window; false when it could not make one. */
static bool wait_for_the_screen(void) {
    bool ready;
    pthread_mutex_lock(&p.lock);
    while (!p.ready && !p.failed) {
        pthread_cond_wait(&p.wake, &p.lock);
    }
    ready = p.ready;
    pthread_mutex_unlock(&p.lock);
    return ready;
}

static bool is_closed(void) {
    bool closed;
    pthread_mutex_lock(&p.lock);
    closed = p.closed;
    pthread_mutex_unlock(&p.lock);
    return closed;
}

static void close_the_screen(pthread_t thread) {
    pthread_mutex_lock(&p.lock);
    p.closed = true;
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
    (void)pthread_join(thread, NULL);
}

#define CHOOSER "/usr/bin/rio-files"
#define FILMS "/root/Videos"

/* **Started with no film** (from the Menu): Files' chooser is asked for one,
 * and its one line of output is the path. False when it was closed. The
 * chooser is run by itself, with no shell between. */
static bool ask_for_a_film(char *path, size_t room) {
    int ends[2];
    pid_t child;
    ssize_t n = 0;
    (void)mkdir(FILMS, 0755);
    if (pipe(ends) != 0 || (child = fork()) < 0) {
        return false;
    }
    if (child == 0) {
        (void)dup2(ends[1], STDOUT_FILENO);
        close(ends[0]), close(ends[1]);
        execl(CHOOSER, CHOOSER, "-choose", "open", FILMS, (char *)NULL);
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

int main(int argc, char **argv) {
    static char asked[1024];
    const char *slash;
    pthread_t thread;
    if (argc < 2 && !ask_for_a_film(asked, sizeof asked)) {
        return 0; /* nothing chosen: nothing to play */
    }
    if (argc < 2) {
        /* Kept for as long as the program runs: a list made inside this block would be gone at its end, and the
         * film's path with it (a file picked in the chooser did not start: Matt, 2026-12-29). */
        static char *chosen[3];
        chosen[0] = argv[0], chosen[1] = asked;
        argv = chosen, argc = 2;
    }
    slash = strrchr(argv[1], '/');
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-vlc: no font\n");
        return 2;
    }
    p.name = slash != NULL ? slash + 1 : argv[1];
    p.bar.volume = 100;
    ui_menu_init(&p.menu, &p.font, 0, titles, 3);
    if (pthread_create(&thread, NULL, renderer, NULL) != 0 || !wait_for_the_screen()) {
        fprintf(stderr, "rio-vlc: no window the GPU can draw (a desktop there: %d)\n", rio_available());
        return 1;
    }
    if (!start_the_film(argv[1], argc - 2, argv + 2)) {
        fprintf(stderr, "rio-vlc: VLC would not play %s: %s\n", argv[1], libvlc_errmsg() != NULL ? libvlc_errmsg() : "no reason given");
    }
    while (p.film != NULL && !is_closed()) {
        do_what_was_chosen();
        follow_the_film();
        nanosleep(&(struct timespec){0, 100000000L}, NULL);
    }
    if (p.film != NULL) {
        libvlc_media_player_stop(p.film);
    }
    close_the_screen(thread);
    return 0;
}
