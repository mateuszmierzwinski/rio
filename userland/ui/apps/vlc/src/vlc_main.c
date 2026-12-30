/* rio-vlc — VLC on RIO's desktop (plan E4.14): VLC's own engine (libvlc:
 * its readers, its clock, its sound through libpulse onto soundd) under a
 * window and a bar of ours, drawn by the GPU.
 *
 *   rio-vlc <file> [VLC's own options, as its command line takes them]
 *
 * **Pictures.** H.264 is decoded by the JH7110's video unit (VLC's module
 * plugin/rio_vpu.c): VLC is handed a stand-in for each frame (vpu_token.h),
 * keeps its time, and when it says the frame is due the renderer here
 * samples the unit's frame where it lies (tests/gpu/gl/vpugl.h's textures,
 * NV12 to RGB in shaders.h's shader) into the window's picture. Anything
 * else FFmpeg decodes on a processor into memory of ours, which is uploaded
 * as a texture. Both are drawn through a shader that adjusts brightness,
 * contrast and saturation (adjust.h). The bar, the menus and the panels are
 * drawn by canvas into a sheet the size of the window's content and laid
 * over the picture. The window's pictures are the GPU's (displayd's
 * REQ_SHOW): the desktop composes the same memory.
 *
 * **Threads.** VLC's picture thread only says what is due. The window's
 * event thread (rio_window's) follows the pointer and the keys: it moves
 * what is on the sheet and asks for the rest by number (`asked`). The main
 * thread does what was asked (everything that is VLC's to do: play, stop,
 * tracks, the equalizer) and asks VLC the time. One thread, the renderer,
 * owns the GL context and the window's pictures, and is woken by the
 * others; `lock` guards what they tell it. No call into VLC is made from one
 * of VLC's own callbacks. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <vlc/vlc.h>

#include "adjust.h"
#include "adjust_panel.h"
#include "clicks.h"
#include "controls.h"
#include "eq_panel.h"
#include "layout.h"
#include "look.h"
#include "speed.h"
#include "tracks.h"
#include "ui_menu.h"
#include "rio_window.h"
#include "vpu_token.h"
#include "vpugl.h"
#include "shaders.h"

#define MOST_W 960  /* the largest picture a window is opened for */
#define MOST_H 540
#define START_W 480 /* the window before a film has said its size, and a song's: room for the longest menu and the equalizer */
#define START_H 252
#define STEP_MS 10000 /* what Left and Right move by */
#define BAR_STAYS_MS 3000 /* in full screen: how long the bar shows after the pointer moved */
#define TICK_NS 50000000L /* the main thread looks every twentieth of a second */
#define ASKED_MAX 8u      /* doings asked for and not yet done */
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

_Static_assert(LAYOUT_PICTURE_TOP == UI_MENU_HEIGHT + 4, "the picture begins four rows under the menu bar");

/* One of the window's two pictures as something to draw into. */
struct target {
    GLuint framebuffer, texture; /* 0: none */
    EGLImage image;
};

static struct {
    pthread_mutex_t lock; /* everything down to `lay`: what the threads tell each other */
    pthread_cond_t wake;
    struct vpu_token token;    /* the unit's frame that is due */
    bool token_due, frame_due; /* a frame of the unit, or one a processor decoded, is to be shown */
    bool sheet_stale;          /* the bar, a menu, a panel or the name changed */
    bool closed, ready, failed;
    bool idle;                 /* the film was stopped: its last picture is shown no more */
    bool full;                 /* full screen is asked for */
    bool bar_shown;            /* in full screen: the pointer moved a moment ago, the bar shows */
    int64_t bar_until_ms;      /* and until when */
    bool loop;                 /* the film begins again when it ends */
    bool eq_stale;             /* the sound's shape changed: the main thread tells VLC */
    struct canvas_rect wanted; /* the picture's size the film asks for (w, h) */
    struct canvas_rect given;  /* the content's size the desktop asked for (w, h: maximized, full screen, put back); w 0: the film's decides */
    struct controls bar;
    struct ui_menu menu;       /* the menu bar under the title bar: the window library's, as every program's */
    uint32_t asked[ASKED_MAX]; /* doings for the main thread, by their numbers, oldest first */
    uint32_t asked_count;
    enum controls_part held;
    uint32_t buttons;
    struct clicks clicks;      /* a press on the picture that may yet be a double click */
    struct eq_facts eq_facts;  /* what VLC says of its equalizer: read before any other thread is */
    struct eq eq;
    struct eq_panel eq_panel;
    struct adjust adjust;
    struct adjust_panel adjust_panel;
    struct tracks audio_tracks, sub_tracks; /* what the Audio and Subtitle menus list */
    uint32_t *frame; /* a processor's picture: frame_w x frame_h, BGRA */
    int32_t frame_w, frame_h;
    struct canvas_rect content; /* the window's content now (w, h): written by the renderer alone, with the lock */
    struct layout lay;          /* and where its parts stand: likewise */

    /* the renderer's own */
    struct glbench gl;
    struct rio_window *window;
    struct target target[2];
    GLuint sheet_texture, frame_texture, yuv, film_rgba, sheet_program, upright;
    GLint yuv_adjust, rgba_adjust;
    int drawing;
    struct canvas sheet; /* the bar, the menus, the panels and the name, the size of the window's content */
    bool sheet_empty;    /* nothing is on it: it is not laid over the picture */
    bool film_shown;     /* a picture is shown: its place is not the name's */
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

/* Set by VLC's threads when the film's tracks changed; the main thread reads the tracks then. */
static atomic_bool tracks_stale;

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

static int64_t now_ms(void) {
    struct timespec t = {0, 0};
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Said with the lock held: the renderer has something to do. */
static void wake_the_renderer(void) {
    pthread_cond_signal(&p.wake);
}

/* Said with the lock held: what is on the sheet changed. */
static void the_sheet_changed(void) {
    p.sheet_stale = true;
    wake_the_renderer();
}

static void on_event(void *self, const struct rio_event *event);

/* ── VLC's thread: what is due ──────────────────────────────────────────── */

/* With the lock: the film says its picture's size. The window follows a new size, unless it is full screen
 * (the desktop's size stays, and the film is fitted into it). */
static void the_film_wants(struct canvas_rect fit) {
    if (fit.w == p.wanted.w && fit.h == p.wanted.h) {
        return;
    }
    p.wanted = fit;
    p.given.w = p.full ? p.given.w : 0;
}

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
    if (!stand_in) {
        the_film_wants(fit);
    }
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
        the_film_wants(controls_fit((int32_t)token.width, (int32_t)token.height, MOST_W, MOST_H));
    } else {
        p.frame_due = true;
    }
    p.idle = false;
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
}

/* VLC says a track came, went or was chosen. Nothing of VLC's is asked from here: the main thread reads the tracks. */
static void on_tracks_changed(const struct libvlc_event_t *event, void *unused) {
    (void)event, (void)unused;
    atomic_store(&tracks_stale, true);
}

/* ── the renderer: the GL context and the window's pictures ─────────────── */

static void forget_target(struct target *t) {
    glDeleteFramebuffers(1, &t->framebuffer), glDeleteTextures(1, &t->texture);
    if (t->image != EGL_NO_IMAGE) {
        eglDestroyImage(p.gl.display, t->image);
    }
    *t = (struct target){0};
}

/* Picture `which` of the window as a framebuffer; none (its framebuffer 0) when it cannot be. */
static struct target window_target(int which) {
    void (*image_as_texture)(GLenum, GLeglImageOES) =
        (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    struct target t = {0};
    int32_t width = 0, height = 0;
    int dmabuf = rio_window_picture(p.window, which, &width, &height);
    const EGLAttrib attrs[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_LINUX_DRM_FOURCC_EXT, ARGB8888,
                               EGL_DMA_BUF_PLANE0_FD_EXT, dmabuf, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                               EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)rio_picture_row(width) * 4, EGL_NONE};
    t.image = dmabuf >= 0 ? eglCreateImage(p.gl.display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs) : EGL_NO_IMAGE;
    if (dmabuf >= 0) {
        close(dmabuf);
    }
    if (t.image == EGL_NO_IMAGE || image_as_texture == NULL) {
        return t;
    }
    glGenTextures(1, &t.texture), glBindTexture(GL_TEXTURE_2D, t.texture);
    image_as_texture(GL_TEXTURE_2D, (GLeglImageOES)t.image);
    glGenFramebuffers(1, &t.framebuffer), glBindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        forget_target(&t);
    }
    return t;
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

/* The window's two pictures as targets and a sheet of its content's size: after it is opened and after each
 * resize. The targets of the size before are let go: each holds the window's memory of then. */
static bool make_the_targets(void) {
    free(p.sheet.px);
    p.sheet = (struct canvas){calloc((size_t)p.content.w * (size_t)p.content.h, 4), p.content.w, p.content.h, p.content.w};
    if (p.sheet.px == NULL) {
        p.sheet = (struct canvas){0}; /* nothing to draw on: nothing is drawn */
    }
    forget_target(&p.target[0]), forget_target(&p.target[1]);
    p.target[1] = window_target(1);
    p.target[0] = window_target(0);
    p.drawing = 0;
    return p.sheet.px != NULL && p.target[0].framebuffer != 0 && p.target[1].framebuffer != 0;
}

/* A quad over the whole viewport whose picture's first row is at the top: the window's first row is GL's row 0. */
static void make_the_quad(void) {
    static const float corners[] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1};
    glGenBuffers(1, &p.upright), glBindBuffer(GL_ARRAY_BUFFER, p.upright);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1), glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
}

/* The player's three programs (shaders.h): the unit's frames and a processor's pictures, both adjusted, and the
 * sheet. Each is vpugl's vertex shader with a fragment shader of ours; a program with one texture reads unit 0. */
static bool make_the_programs(void) {
    p.yuv = vpugl_program_of(vpugl_vertex_text, film_yuv_fragment_text);
    p.film_rgba = vpugl_program_of(vpugl_vertex_text, film_rgba_fragment_text);
    p.sheet_program = vpugl_program_of(vpugl_vertex_text, sheet_fragment_text);
    if (p.yuv == 0 || p.film_rgba == 0 || p.sheet_program == 0) {
        return false;
    }
    p.yuv_adjust = glGetUniformLocation(p.yuv, "adjust");
    p.rgba_adjust = glGetUniformLocation(p.film_rgba, "adjust");
    p.sheet_texture = plain_texture(), p.frame_texture = plain_texture();
    make_the_quad();
    return true;
}

/* The context, the window, its targets. Says how it went to whoever waits for `ready`. */
static bool open_the_screen(void) {
    bool ok = glbench_open(&p.gl, START_W, START_H) == 0 && make_the_programs();
    p.content = layout_content(p.wanted);
    p.lay = layout_of(p.content.w, p.content.h, p.wanted, false);
    if (ok) {
        rio_use_gpu();
        rio_pictures_see_through();
        p.window = rio_window_open(p.content.w, p.content.h, "VLC media player", on_event, NULL);
        ok = p.window != NULL && make_the_targets();
    }
    pthread_mutex_lock(&p.lock);
    p.ready = ok, p.failed = !ok, p.sheet_stale = true;
    pthread_cond_broadcast(&p.wake);
    pthread_mutex_unlock(&p.lock);
    return ok;
}

/* The window made the size asked for (the film's, or the desktop's); true when its size changed. A size the
 * window cannot be is given up: the one it has is kept as if the desktop had asked for it, so that the same
 * size is not asked for again and again. */
static bool follow_the_size(struct canvas_rect content) {
    bool made;
    if (content.w == p.content.w && content.h == p.content.h) {
        return false;
    }
    made = rio_window_resize(p.window, content.w, content.h);
    pthread_mutex_lock(&p.lock);
    p.content = made ? (struct canvas_rect){0, 0, content.w, content.h} : p.content;
    p.given = made ? p.given : p.content;
    pthread_mutex_unlock(&p.lock);
    if (!made) {
        fprintf(stderr, "rio-vlc: the window would not be %dx%d\n", content.w, content.h);
    } else if (!make_the_targets()) {
        fprintf(stderr, "rio-vlc: the resized window's pictures are not the GPU's\n");
    }
    return made;
}

/* What the renderer was woken for, taken with the lock. */
struct work {
    struct vpu_token token;
    struct canvas_rect content;   /* the size the window's content should have */
    struct canvas_rect film;      /* the picture's size the film asks for */
    struct adjust_uniform adjust; /* the picture's colours, as the shader takes them */
    bool token_due, frame_due, sheet_stale, closed, idle, full;
};

static bool same_place(struct canvas_rect a, struct canvas_rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

/* Where the window's parts stand for this work: the picture, the bar, the panels. True when the picture or the
 * bar moved. The event thread reads them with the lock. */
static bool place_the_parts(const struct work *w) {
    struct layout lay = layout_of(p.content.w, p.content.h, w->film, w->full);
    bool moved = !same_place(lay.picture, p.lay.picture) || lay.bar_top != p.lay.bar_top || lay.chrome != p.lay.chrome;
    pthread_mutex_lock(&p.lock);
    p.lay = lay;
    p.bar.width = p.content.w;
    p.eq_panel.at = layout_panel(p.content.w, &lay, EQ_PANEL_W, EQ_PANEL_H);
    p.adjust_panel.at = layout_panel(p.content.w, &lay, ADJUST_PANEL_W, ADJUST_PANEL_H);
    pthread_mutex_unlock(&p.lock);
    return moved;
}

/* With the lock: whether the bar shows (always in a window; in full screen for a while after the pointer moved). */
static bool bar_is_shown(void) {
    return p.lay.chrome || p.bar_shown;
}

/* With the lock: the sheet's parts drawn, the lowest first. False when there was nothing to draw. */
static bool draw_the_parts(void) {
    bool bar = bar_is_shown(), panel = p.eq_panel.open || p.adjust_panel.open;
    if (bar) {
        p.bar.over_picture = !p.lay.chrome;
        controls_draw(&p.sheet, p.lay.bar_top, &p.font, &p.bar);
    }
    if (!p.film_shown) {
        (void)canvas_text(&p.sheet, &p.font, p.lay.picture.x + 8, p.lay.picture.y + p.lay.picture.h / 2 + 6, 17.0f, p.name,
                          p.lay.chrome ? look_ink() : canvas_rgba(255, 255, 255, 255));
    }
    eq_panel_draw(&p.sheet, &p.font, &p.eq_panel, &p.eq_facts, &p.eq);
    adjust_panel_draw(&p.sheet, &p.font, &p.adjust_panel, &p.adjust);
    if (p.lay.chrome) {
        ui_menu_draw(&p.menu, &p.sheet); /* last: an open list lies over everything else */
    }
    return bar || panel || !p.film_shown;
}

/* The sheet drawn again (the bar, the name where no picture is, the panels, the menus) and uploaded. What it
 * shows is the lock's. */
static void draw_the_sheet(void) {
    canvas_fill(&p.sheet, (struct canvas_rect){0, 0, p.sheet.width, p.sheet.height}, 0);
    pthread_mutex_lock(&p.lock);
    p.sheet_empty = !draw_the_parts();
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

/* The picture drawn in its place with its colours adjusted, by which kind it is: 1 the unit's, 2 a processor's,
 * 0 none. */
static void draw_the_picture(int kind, const struct vpu_token *token, struct adjust_uniform adjust) {
    const struct vpugl_frame *f = kind == 1 ? unit_frame(token) : NULL;
    glViewport(p.lay.picture.x, p.lay.picture.y, p.lay.picture.w, p.lay.picture.h);
    glDisable(GL_BLEND);
    if (f != NULL) {
        glUseProgram(p.yuv);
        glUniform3f(p.yuv_adjust, adjust.brightness, adjust.contrast, adjust.saturation);
        vpugl_bind(f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    } else if (kind == 2) {
        glUseProgram(p.film_rgba);
        glUniform3f(p.rgba_adjust, adjust.brightness, adjust.contrast, adjust.saturation);
        glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.frame_texture);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

/* The sheet laid over the whole content. */
static void lay_the_sheet_over(void) {
    glViewport(0, 0, p.content.w, p.content.h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); /* the sheet's pixels are premultiplied */
    glUseProgram(p.sheet_program);
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, p.sheet_texture);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* One picture of the window: clear (to the window's glass, or to black in full screen), the film's picture, the
 * sheet over it; shown, and the other drawn next. */
static void draw_and_show(int kind, const struct vpu_token *token, struct adjust_uniform adjust) {
    static const int32_t all[4] = {0, 0, 0, 0};
    glBindFramebuffer(GL_FRAMEBUFFER, p.target[p.drawing].framebuffer);
    glViewport(0, 0, p.content.w, p.content.h);
    glClearColor(0, 0, 0, p.lay.chrome ? 0.0f : 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_the_picture(kind, token, adjust);
    if (!p.sheet_empty) {
        lay_the_sheet_over();
    }
    glFinish();
    (void)rio_window_show(p.window, p.drawing, p.content.w, p.content.h, all);
    p.drawing ^= 1;
}

/* With the lock: the size the window's content should have: the desktop's word, or else the film's. */
static struct canvas_rect content_wanted(void) {
    return p.given.w > 0 ? p.given : layout_content(p.wanted);
}

/* With the lock. */
static bool nothing_to_do(void) {
    struct canvas_rect content = content_wanted();
    return !p.token_due && !p.frame_due && !p.sheet_stale && !p.closed && content.w == p.content.w && content.h == p.content.h;
}

static struct work wait_for_work(void) {
    struct work w;
    pthread_mutex_lock(&p.lock);
    while (nothing_to_do()) {
        pthread_cond_wait(&p.wake, &p.lock);
    }
    w = (struct work){.token = p.token, .content = content_wanted(), .film = p.wanted, .adjust = adjust_uniform_of(&p.adjust),
                      .token_due = p.token_due, .frame_due = p.frame_due, .sheet_stale = p.sheet_stale, .closed = p.closed,
                      .idle = p.idle, .full = p.full};
    p.token_due = p.frame_due = p.sheet_stale = false;
    pthread_mutex_unlock(&p.lock);
    return w;
}

/* The renderer: until the window is closed, what was asked for is drawn. The last picture is kept, so that a bar
 * that changes while the film stands still is drawn over the same picture: the unit's frames before the one shown
 * go back to it, the one shown when the next is. A film that was stopped shows no picture. */
static void *renderer(void *unused) {
    static struct vpu_token last;
    int kind = 0;
    (void)unused;
    if (!open_the_screen()) {
        return NULL;
    }
    for (struct work w = wait_for_work(); !w.closed; w = wait_for_work()) {
        bool resized = follow_the_size(w.content), moved = place_the_parts(&w);
        kind = w.idle ? 0 : w.token_due ? 1 : w.frame_due ? 2 : kind;
        last = w.token_due ? w.token : last;
        if (w.frame_due) {
            upload_the_frame();
        }
        if (w.sheet_stale || resized || moved || p.film_shown != (kind != 0)) {
            p.film_shown = kind != 0;
            draw_the_sheet();
        }
        if (w.token_due && w.token.displayed != NULL) {
            /* The frames before this one go back before it is drawn, not after: the unit has two to spare and
             * decodes the next picture only once it has one back, so every millisecond here is the next
             * picture's lateness. This one stays ours: the bar may be drawn over it again. */
            w.token.displayed(w.token.serial, w.token.sequence - 1u);
        }
        draw_and_show(kind, &last, w.adjust);
    }
    rio_window_close(p.window);
    return NULL;
}

/* ── the window's events (rio_window's thread) ──────────────────────────── */

enum {
    ID_NOTHING = 1, /* an item that only says something */
    ID_OPEN, ID_QUIT, ID_ESCAPE,
    ID_PLAY = 10, ID_STOP, ID_LOOP, ID_BACK, ID_FORWARD,
    ID_SPEED = 20, /* and the SPEEDS - 1 after it: speed.h's, slowest first */
    ID_MUTE = 40, ID_EQUALIZER,
    ID_LOUDER = 50, ID_QUIETER, ID_KEY_LOUDER, ID_KEY_QUIETER, /* in volume_steps' order */
    ID_FULL = 60, ID_ADJUST,
    ID_AUDIO_TRACK = 100, /* and the TRACKS_MAX - 1 after it: the Audio menu's tracks, in the list's order */
    ID_SUB_TRACK = 200    /* likewise the Subtitle menu's */
};

enum { TITLE_MEDIA, TITLE_PLAYBACK, TITLE_AUDIO, TITLE_VIDEO, TITLE_SUBTITLE, TITLES };
#define PLAYBACK_FIXED 7u /* the Playback menu's items before the speeds */
#define LOOP_ITEM 2u
#define AUDIO_FIXED 4u    /* the Audio menu's items before the line and the tracks */
#define FULL_ITEM 0u

/* VLC's own menu bar is its Qt interface's, which is not here: these are the
 * engine's doings a person asks for most, under the names VLC gives them. The
 * speeds and the tracks are filled in when the program starts and when a film
 * says its tracks. */
static struct ui_menu_item media_items[] = {{"Open File...", ID_OPEN, false}, {"Quit", ID_QUIT, false}};
static struct ui_menu_item playback_items[PLAYBACK_FIXED + SPEEDS] = {
    {"Play / Pause", ID_PLAY, false}, {"Stop", ID_STOP, false},       {"Loop", ID_LOOP, false}, {NULL, 0, false},
    {"Jump Backward", ID_BACK, false}, {"Jump Forward", ID_FORWARD, false}, {NULL, 0, false}};
static struct ui_menu_item audio_items[AUDIO_FIXED + 1u + TRACKS_MAX] = {{"Mute", ID_MUTE, false},
                                                                         {"Increase Volume", ID_LOUDER, false},
                                                                         {"Decrease Volume", ID_QUIETER, false},
                                                                         {"Equalizer...", ID_EQUALIZER, false}};
static struct ui_menu_item video_items[] = {{"Full Screen", ID_FULL, false}, {"Adjust...", ID_ADJUST, false}};
static struct ui_menu_item subtitle_items[TRACKS_MAX] = {{"No subtitle tracks", ID_NOTHING, false}};
static struct ui_menu_title titles[TITLES] = {{"Media", media_items, 2},
                                              {"Playback", playback_items, PLAYBACK_FIXED + SPEEDS},
                                              {"Audio", audio_items, AUDIO_FIXED},
                                              {"Video", video_items, 2},
                                              {"Subtitle", subtitle_items, 1}};

/* With the lock: doing `id` is asked of the main thread (0: nothing). One more than it has room for is dropped. */
static void ask(uint32_t id) {
    if (id != 0 && p.asked_count < ASKED_MAX) {
        p.asked[p.asked_count++] = id;
    }
}

static void set_volume(int32_t volume) {
    p.bar.volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
}

/* With the lock: in full screen the bar shows from now for BAR_STAYS_MS. */
static void show_the_bar_a_while(void) {
    p.bar_shown = true;
    p.bar_until_ms = now_ms() + BAR_STAYS_MS;
}

/* With the lock: whether (x, y) is where a click means the film: its picture in a window, anywhere but the
 * shown bar in full screen. */
static bool on_the_picture(int32_t x, int32_t y) {
    if (bar_is_shown() && y >= p.lay.bar_top) {
        return false;
    }
    return !p.lay.chrome || panel_inside(p.lay.picture, x, y);
}

/* With the lock: the menu bar is given the event first; true when it was the menu's. There is no menu bar in
 * full screen. */
static bool menu_took(const struct rio_event *ev) {
    struct ui_menu_result m;
    if (!p.lay.chrome) {
        return false;
    }
    m = ui_menu_pointer(&p.menu, ev->x, ev->y, ev->buttons);
    ask(m.chosen); /* the main thread does it: it may wait for a chooser */
    return m.taken || ui_menu_is_open(&p.menu);
}

/* With the lock: the open panel is given the event; true when it was the panel's. */
static bool panel_took(const struct rio_event *ev, bool pressed, bool held) {
    struct panel_result eq = eq_panel_pointer(&p.eq_panel, &p.eq_facts, &p.eq, ev->x, ev->y, pressed, held);
    struct panel_result adjust = adjust_panel_pointer(&p.adjust_panel, &p.adjust, ev->x, ev->y, pressed, held);
    p.eq_stale = p.eq_stale || eq.changed;
    return eq.taken || adjust.taken;
}

/* With the lock: a press on the picture. It does nothing by itself (clicks.h): the second of a double click asks
 * for full screen; a press that was a single click by itself asks to play or pause, here when the next press
 * shows it, otherwise from the main thread once it has waited. */
static void picture_pressed(int32_t x, int32_t y) {
    enum clicks_said said = clicks_press(&p.clicks, now_ms(), x, y);
    ask(said == CLICKS_DOUBLE ? ID_FULL : said == CLICKS_SINGLE_THEN_WAITS ? ID_PLAY : 0);
}

/* What a press on each of the bar's parts asks of the main thread; 0 for the lines, which are followed here. */
static const uint32_t part_asks[] = {[CONTROLS_NOTHING] = 0, [CONTROLS_SEEK] = 0,       [CONTROLS_PLAY] = ID_PLAY,
                                     [CONTROLS_VOLUME] = 0,  [CONTROLS_STOP] = ID_STOP, [CONTROLS_LOOP] = ID_LOOP};

/* With the lock: a pointer event that is neither the menu's nor a panel's: the bar's buttons and lines, the picture. */
static void bar_and_picture(const struct rio_event *ev, bool pressed, bool held) {
    enum controls_part part = bar_is_shown() ? controls_at(&p.bar, ev->x, ev->y - p.lay.bar_top) : CONTROLS_NOTHING;
    p.bar.lit = part;
    p.held = pressed ? part : held ? p.held : CONTROLS_NOTHING;
    if (pressed) {
        ask(part_asks[part]);
    }
    if (pressed && part == CONTROLS_NOTHING && on_the_picture(ev->x, ev->y)) {
        picture_pressed(ev->x, ev->y);
    }
    if (held && p.held == CONTROLS_SEEK && p.bar.length_ms > 0) {
        libvlc_media_player_set_time(p.film, controls_seek_ms(&p.bar, ev->x));
    }
    if (held && p.held == CONTROLS_VOLUME) {
        set_volume(controls_volume_at(&p.bar, ev->x));
    }
}

/* Called with the lock. */
static void on_pointer(const struct rio_event *ev) {
    bool held = (ev->buttons & 1u) != 0, pressed = held && (p.buttons & 1u) == 0;
    bool taken = menu_took(ev) || panel_took(ev, pressed, held);
    p.buttons = ev->buttons;
    if (!p.lay.chrome) {
        show_the_bar_a_while();
    }
    if (taken) {
        p.bar.lit = p.held = CONTROLS_NOTHING;
        return;
    }
    bar_and_picture(ev, pressed, held);
}

/* A key and the doing it asks for. */
struct key_asks {
    uint32_t keysym, id;
};

static const struct key_asks keys[] = {{' ', ID_PLAY},        {KEY_LEFT, ID_BACK},         {KEY_RIGHT, ID_FORWARD},
                                       {KEY_UP, ID_KEY_LOUDER}, {KEY_DOWN, ID_KEY_QUIETER}, {KEY_ESCAPE, ID_ESCAPE},
                                       {'q', ID_QUIT},        {'f', ID_FULL},              {'F', ID_FULL}};

/* Called with the lock. */
static void on_key(uint32_t keysym) {
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (keys[i].keysym == keysym) {
            ask(keys[i].id);
        }
    }
}

/* Called with the lock: the desktop asks for a content of this size (maximized, full screen, or put back). */
static void on_resize(int32_t width, int32_t height) {
    if (width > 0 && height > 0) {
        p.given = (struct canvas_rect){0, 0, width, height};
    }
}

/* Called with the lock: a pointer's or a key's event, which mean something only once there is a film. */
static void on_input(const struct rio_event *event) {
    if (p.film == NULL) {
        return;
    }
    if (event->kind == RIO_POINTER) {
        on_pointer(event);
    } else if (event->down) {
        on_key(event->keysym);
    }
}

static void on_event(void *self, const struct rio_event *event) {
    (void)self;
    pthread_mutex_lock(&p.lock);
    switch (event->kind) {
    case RIO_POINTER:
    case RIO_KEY:
        on_input(event);
        break;
    case RIO_RESIZE:
        on_resize(event->x, event->y);
        break;
    case RIO_CLOSE:
        p.closed = true;
        break;
    default:
        break;
    }
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

/* ── the main thread: VLC's engine, what was asked, and the bar's clock ─── */

static bool ask_for_a_film(char *path, size_t room);

/* A path's last part: the file's name. */
static const char *file_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

/* Another film in the same player and window: asked for with Files' chooser. */
static void open_another_film(uint32_t id) {
    static char asked[1024];
    libvlc_media_t *media = ask_for_a_film(asked, sizeof asked) ? libvlc_media_new_path(p.vlc, asked) : NULL;
    (void)id;
    if (media == NULL) {
        return;
    }
    libvlc_media_player_stop(p.film);
    libvlc_media_player_set_media(p.film, media);
    libvlc_media_release(media);
    pthread_mutex_lock(&p.lock);
    p.name = file_name(asked);
    p.sheet_stale = true;
    pthread_mutex_unlock(&p.lock);
    (void)libvlc_media_player_play(p.film);
}

static void quit(uint32_t id) {
    (void)id;
    pthread_mutex_lock(&p.lock);
    p.closed = true;
    wake_the_renderer();
    pthread_mutex_unlock(&p.lock);
}

/* The film from its beginning: after it ended, or was stopped. */
static void play_from_the_start(void) {
    libvlc_media_player_stop(p.film);
    (void)libvlc_media_player_play(p.film);
}

/* Play, or pause; a film that ended or was stopped begins again. */
static void play_or_pause(uint32_t id) {
    libvlc_state_t state = libvlc_media_player_get_state(p.film);
    (void)id;
    if (state == libvlc_Ended || state == libvlc_Stopped || state == libvlc_Error) {
        play_from_the_start();
    } else {
        libvlc_media_player_pause(p.film);
    }
}

/* Stop: the film ends here, and the window shows what it shows before a film (its name). VLC has let its last
 * picture go when its stop returns: no picture comes after `idle` is said. */
static void stop_the_film(uint32_t id) {
    (void)id;
    libvlc_media_player_stop(p.film);
    pthread_mutex_lock(&p.lock);
    p.token_due = p.frame_due = false;
    p.idle = true;
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

static void toggle_loop(uint32_t id) {
    (void)id;
    pthread_mutex_lock(&p.lock);
    p.loop = !p.loop;
    p.bar.looping = playback_items[LOOP_ITEM].checked = p.loop;
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

/* Ten seconds back or forward. */
static void jump(uint32_t id) {
    libvlc_media_player_set_time(p.film, libvlc_media_player_get_time(p.film) + (id == ID_BACK ? -STEP_MS : STEP_MS));
}

/* One of the Playback menu's speeds: VLC is told, and the menu marks it. */
static void set_the_speed(uint32_t id) {
    uint32_t index = id - ID_SPEED;
    (void)libvlc_media_player_set_rate(p.film, speed_rate(index));
    pthread_mutex_lock(&p.lock);
    for (uint32_t i = 0; i < SPEEDS; i++) {
        playback_items[PLAYBACK_FIXED + i].checked = i == index;
    }
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

static void toggle_mute(uint32_t id) {
    (void)id;
    libvlc_audio_toggle_mute(p.film);
}

/* What each way of asking changes the volume by, from ID_LOUDER on: the menu's items, then the Up and Down keys. */
static const int32_t volume_steps[] = {10, -10, 5, -5};

/* The bar's volume changed; follow_the_film tells VLC. */
static void change_the_volume(uint32_t id) {
    pthread_mutex_lock(&p.lock);
    set_volume(p.bar.volume + volume_steps[id - ID_LOUDER]);
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

/* One of the two panels opened over the picture, the other shut: they stand in the same place. */
static void open_a_panel(bool equalizer) {
    pthread_mutex_lock(&p.lock);
    p.eq_panel.open = equalizer, p.eq_panel.choosing = false, p.eq_panel.held = PANEL_NOT_HELD;
    p.adjust_panel.open = !equalizer, p.adjust_panel.held = PANEL_NOT_HELD;
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

static void open_the_equalizer(uint32_t id) {
    (void)id;
    open_a_panel(true);
}

static void open_the_adjustments(uint32_t id) {
    (void)id;
    open_a_panel(false);
}

/* Full screen, or back: the desktop is asked, and its answer is a new size for the window (RIO_RESIZE), which
 * the renderer follows. Until then the picture has the window as it is. The menu bar is not there in full
 * screen and the bar shows only for a while. */
static void toggle_full_screen(uint32_t id) {
    bool full;
    (void)id;
    pthread_mutex_lock(&p.lock);
    full = p.full = !p.full;
    video_items[FULL_ITEM].checked = full;
    ui_menu_close(&p.menu);
    show_the_bar_a_while();
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
    rio_window_fullscreen(p.window, full);
}

/* Escape leaves one thing: an open panel, else full screen, else the program. */
static void leave_one_thing(uint32_t id) {
    bool panel, full;
    pthread_mutex_lock(&p.lock);
    panel = p.eq_panel.open || p.adjust_panel.open;
    full = !panel && p.full;
    p.eq_panel.open = p.adjust_panel.open = false;
    p.closed = p.closed || (!panel && !full);
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
    if (full) {
        toggle_full_screen(id);
    }
}

/* Track `index` of a menu's list chosen: VLC is told with `set`, and the tracks are read again for the mark. */
static void choose_a_track(const struct tracks *list, uint32_t index, int (*set)(libvlc_media_player_t *, int)) {
    int32_t track;
    pthread_mutex_lock(&p.lock);
    track = tracks_id_at(list, index);
    pthread_mutex_unlock(&p.lock);
    if (track != TRACKS_NONE) {
        (void)set(p.film, track);
        atomic_store(&tracks_stale, true);
    }
}

static void choose_the_audio_track(uint32_t id) {
    choose_a_track(&p.audio_tracks, id - ID_AUDIO_TRACK, libvlc_audio_set_track);
}

static void choose_the_sub_track(uint32_t id) {
    choose_a_track(&p.sub_tracks, id - ID_SUB_TRACK, libvlc_video_set_spu);
}

/* A doing: the numbers that ask for it (a menu's item, a key, a button of the bar) and what is run for them, on
 * the main thread, with the number. */
struct doing {
    uint32_t first, last;
    void (*run)(uint32_t id);
};

static const struct doing doings[] = {
    {ID_OPEN, ID_OPEN, open_another_film},
    {ID_QUIT, ID_QUIT, quit},
    {ID_ESCAPE, ID_ESCAPE, leave_one_thing},
    {ID_PLAY, ID_PLAY, play_or_pause},
    {ID_STOP, ID_STOP, stop_the_film},
    {ID_LOOP, ID_LOOP, toggle_loop},
    {ID_BACK, ID_FORWARD, jump},
    {ID_SPEED, ID_SPEED + SPEEDS - 1u, set_the_speed},
    {ID_MUTE, ID_MUTE, toggle_mute},
    {ID_EQUALIZER, ID_EQUALIZER, open_the_equalizer},
    {ID_LOUDER, ID_KEY_QUIETER, change_the_volume},
    {ID_FULL, ID_FULL, toggle_full_screen},
    {ID_ADJUST, ID_ADJUST, open_the_adjustments},
    {ID_AUDIO_TRACK, ID_AUDIO_TRACK + TRACKS_MAX - 1u, choose_the_audio_track},
    {ID_SUB_TRACK, ID_SUB_TRACK + TRACKS_MAX - 1u, choose_the_sub_track},
};

/* The doing a number asks for is run; a number that asks for none (ID_NOTHING) does nothing. */
static void do_one(uint32_t id) {
    for (size_t i = 0; i < sizeof doings / sizeof doings[0]; i++) {
        if (id >= doings[i].first && id <= doings[i].last) {
            doings[i].run(id);
            return;
        }
    }
}

/* What the menus, the keys and the bar asked for, done here, on the thread that may wait, in the order asked. */
static void do_what_was_asked(void) {
    uint32_t asked[ASKED_MAX], count;
    pthread_mutex_lock(&p.lock);
    count = p.asked_count, p.asked_count = 0;
    memcpy(asked, p.asked, sizeof asked);
    pthread_mutex_unlock(&p.lock);
    for (uint32_t i = 0; i < count; i++) {
        do_one(asked[i]);
    }
}

/* What the pointer left to time: a press on the picture that stayed a single click plays or pauses now, and
 * the bar of a full screen is put away once the pointer has rested (not while it holds one of the bar's parts). */
static void follow_the_pointer(void) {
    int64_t now = now_ms();
    pthread_mutex_lock(&p.lock);
    if (clicks_single_due(&p.clicks, now)) {
        ask(ID_PLAY);
    }
    if (p.full && p.bar_shown && now >= p.bar_until_ms && p.held == CONTROLS_NOTHING) {
        p.bar_shown = false;
        p.bar.lit = CONTROLS_NOTHING;
        the_sheet_changed();
    }
    pthread_mutex_unlock(&p.lock);
}

/* The bar is told what VLC said; the renderer is told when it differs (a quarter second, or anything else) and
 * the bar is there to show it. */
static void tell_the_bar(const struct controls *now) {
    pthread_mutex_lock(&p.lock);
    if (now->time_ms != p.bar.time_ms || now->length_ms != p.bar.length_ms || now->playing != p.bar.playing) {
        p.bar.time_ms = now->time_ms, p.bar.length_ms = now->length_ms, p.bar.playing = now->playing;
        if (bar_is_shown()) {
            the_sheet_changed();
        }
    }
    pthread_mutex_unlock(&p.lock);
}

/* What the bar shows is asked of VLC, and VLC is told the bar's volume. A film that ended begins again while
 * Loop is on. */
static void follow_the_film(void) {
    struct controls now;
    bool loop;
    pthread_mutex_lock(&p.lock);
    now = p.bar, loop = p.loop;
    pthread_mutex_unlock(&p.lock);
    now.time_ms = libvlc_media_player_get_time(p.film) / 250 * 250;
    now.length_ms = libvlc_media_player_get_length(p.film);
    now.playing = libvlc_media_player_is_playing(p.film) != 0;
    if (libvlc_audio_get_volume(p.film) >= 0 && libvlc_audio_get_volume(p.film) != now.volume) {
        (void)libvlc_audio_set_volume(p.film, now.volume);
    }
    if (loop && libvlc_media_player_get_state(p.film) == libvlc_Ended) {
        play_from_the_start();
    }
    tell_the_bar(&now);
}

/* VLC is given the sound's shape: an equalizer of its own with the preamp and every band as they are set, or
 * none when it is off. VLC keeps what it was given for the films that follow in the same player, and no hold
 * on the equalizer itself. */
static void tell_the_equalizer(const struct eq *shape) {
    libvlc_equalizer_t *equalizer = shape->on ? libvlc_audio_equalizer_new() : NULL;
    if (equalizer != NULL) {
        (void)libvlc_audio_equalizer_set_preamp(equalizer, shape->preamp);
        for (uint32_t band = 0; band < p.eq_facts.bands; band++) {
            (void)libvlc_audio_equalizer_set_amp_at_index(equalizer, shape->amp[band], band);
        }
    }
    (void)libvlc_media_player_set_equalizer(p.film, equalizer);
    libvlc_audio_equalizer_release(equalizer);
}

/* VLC's list of tracks copied, and given back to VLC. */
static void read_tracks(struct tracks *into, libvlc_track_description_t *list) {
    tracks_clear(into);
    for (const libvlc_track_description_t *t = list; t != NULL; t = t->p_next) {
        (void)tracks_add(into, t->i_id, t->psz_name);
    }
    if (list != NULL) {
        libvlc_track_description_list_release(list);
    }
}

/* With the lock: a list's tracks as a menu's items from `first_id` on, the one in use marked. How many. */
static uint32_t track_items(struct ui_menu_item *out, const struct tracks *list, int32_t in_use, uint32_t first_id) {
    for (uint32_t i = 0; i < list->count; i++) {
        out[i] = (struct ui_menu_item){list->name[i], first_id + i, list->id[i] == in_use};
    }
    return list->count;
}

/* With the lock: the Audio menu's tracks under a line after its fixed items, and the Subtitle menu's (or its one
 * item that says there are none). */
static void list_the_tracks(int32_t audio_in_use, int32_t sub_in_use) {
    uint32_t audio = track_items(audio_items + AUDIO_FIXED + 1u, &p.audio_tracks, audio_in_use, ID_AUDIO_TRACK);
    uint32_t subs = track_items(subtitle_items, &p.sub_tracks, sub_in_use, ID_SUB_TRACK);
    audio_items[AUDIO_FIXED] = (struct ui_menu_item){NULL, 0, false};
    titles[TITLE_AUDIO].items = audio > 0 ? AUDIO_FIXED + 1u + audio : AUDIO_FIXED;
    if (subs == 0) {
        subtitle_items[0] = (struct ui_menu_item){"No subtitle tracks", ID_NOTHING, false};
    }
    titles[TITLE_SUBTITLE].items = subs > 0 ? subs : 1u;
}

/* The film's audio and subtitle tracks asked of VLC, by VLC's own descriptions ("Disable" is VLC's too), and the
 * two menus made of them. Asked when VLC said a track came, went or was chosen: tracks are known only once a
 * film plays. */
static void read_the_tracks(void) {
    static struct tracks audio, subs;
    int audio_in_use, sub_in_use;
    read_tracks(&audio, libvlc_audio_get_track_description(p.film));
    read_tracks(&subs, libvlc_video_get_spu_description(p.film));
    audio_in_use = libvlc_audio_get_track(p.film), sub_in_use = libvlc_video_get_spu(p.film);
    pthread_mutex_lock(&p.lock);
    p.audio_tracks = audio, p.sub_tracks = subs;
    list_the_tracks(audio_in_use, sub_in_use);
    the_sheet_changed();
    pthread_mutex_unlock(&p.lock);
}

/* What changed and is VLC's to hear or to say: the sound's shape, the film's tracks. */
static void follow_the_settings(void) {
    struct eq shape;
    bool stale;
    pthread_mutex_lock(&p.lock);
    stale = p.eq_stale, p.eq_stale = false;
    shape = p.eq;
    pthread_mutex_unlock(&p.lock);
    if (stale) {
        tell_the_equalizer(&shape);
    }
    if (atomic_exchange(&tracks_stale, false)) {
        read_the_tracks();
    }
}

/* VLC's pictures are told to us, and its word that the film's tracks changed. */
static void hear_the_film(libvlc_media_player_t *film) {
    static const libvlc_event_type_t about_tracks[] = {libvlc_MediaPlayerESAdded, libvlc_MediaPlayerESDeleted,
                                                       libvlc_MediaPlayerESSelected, libvlc_MediaPlayerPlaying};
    libvlc_event_manager_t *events = libvlc_media_player_event_manager(film);
    libvlc_video_set_callbacks(film, picture_lock, picture_unlock, picture_display, NULL);
    libvlc_video_set_format_callbacks(film, picture_format, NULL);
    for (size_t i = 0; i < sizeof about_tracks / sizeof about_tracks[0]; i++) {
        (void)libvlc_event_attach(events, about_tracks[i], on_tracks_changed, NULL);
    }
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
    hear_the_film(film);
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

/* The film to play: the command line's, or else one asked for with the chooser, kept for as long as the program
 * runs (a file picked in the chooser did not start while its path lived in a block that had ended: Matt,
 * 2026-12-29). NULL when nothing was chosen. */
static const char *film_to_play(int argc, char **argv) {
    static char asked[1024];
    if (argc >= 2) {
        return argv[1];
    }
    return ask_for_a_film(asked, sizeof asked) ? asked : NULL;
}

/* One of VLC's presets read: its name, its preamp and its bands. */
static void read_a_preset(struct eq_preset *into, unsigned index, uint32_t bands) {
    libvlc_equalizer_t *equalizer = libvlc_audio_equalizer_new_from_preset(index);
    const char *name = libvlc_audio_equalizer_get_preset_name(index);
    snprintf(into->name, sizeof into->name, "%s", name != NULL ? name : "Preset");
    if (equalizer == NULL) {
        return;
    }
    into->preamp = libvlc_audio_equalizer_get_preamp(equalizer);
    for (uint32_t band = 0; band < bands; band++) {
        into->amp[band] = libvlc_audio_equalizer_get_amp_at_index(equalizer, band);
    }
    libvlc_audio_equalizer_release(equalizer);
}

/* What VLC says of its equalizer, read once: the bands' frequencies and every preset. The shape starts as the
 * first preset (VLC's "Flat"), off. */
static void read_the_equalizer(void) {
    struct eq_facts *facts = &p.eq_facts;
    unsigned bands = libvlc_audio_equalizer_get_band_count(), presets = libvlc_audio_equalizer_get_preset_count();
    facts->bands = bands < EQ_BANDS ? bands : EQ_BANDS;
    facts->presets = presets < EQ_PRESETS ? presets : EQ_PRESETS;
    for (uint32_t band = 0; band < facts->bands; band++) {
        facts->hz[band] = libvlc_audio_equalizer_get_band_frequency(band);
    }
    for (uint32_t i = 0; i < facts->presets; i++) {
        read_a_preset(&facts->preset[i], i, facts->bands);
    }
    eq_use_preset(&p.eq, facts, 0);
}

/* What the program starts with, set before any other thread is: the name shown until a picture is, the window
 * of no film yet, the volume, the menus with their speeds, the equalizer's facts. */
static void set_the_start(const char *film) {
    p.name = file_name(film);
    p.wanted = (struct canvas_rect){0, 0, START_W, START_H};
    p.bar.volume = 100;
    p.eq_panel.held = p.adjust_panel.held = PANEL_NOT_HELD;
    for (uint32_t i = 0; i < SPEEDS; i++) {
        playback_items[PLAYBACK_FIXED + i] = (struct ui_menu_item){speed_label(i), ID_SPEED + i, i == SPEED_NORMAL};
    }
    ui_menu_init(&p.menu, &p.font, 0, titles, TITLES);
    read_the_equalizer();
}

/* The main thread's round until the window is closed; then the film is stopped and the screen given back. */
static void run_until_closed(void) {
    while (p.film != NULL && !is_closed()) {
        follow_the_pointer();
        do_what_was_asked();
        follow_the_film();
        follow_the_settings();
        nanosleep(&(struct timespec){0, TICK_NS}, NULL);
    }
    if (p.film != NULL) {
        libvlc_media_player_stop(p.film);
    }
    rio_window_fullscreen(p.window, false);
}

int main(int argc, char **argv) {
    const char *film = film_to_play(argc, argv);
    pthread_t thread;
    if (film == NULL) {
        return 0; /* nothing chosen: nothing to play */
    }
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-vlc: no font\n");
        return 2;
    }
    set_the_start(film);
    if (pthread_create(&thread, NULL, renderer, NULL) != 0 || !wait_for_the_screen()) {
        fprintf(stderr, "rio-vlc: no window the GPU can draw (a desktop there: %d)\n", rio_available());
        return 1;
    }
    if (!start_the_film(film, argc > 2 ? argc - 2 : 0, argv + 2)) {
        fprintf(stderr, "rio-vlc: VLC would not play %s: %s\n", film, libvlc_errmsg() != NULL ? libvlc_errmsg() : "no reason given");
    }
    run_until_closed();
    close_the_screen(thread);
    return 0;
}
