/* glwindow — a window on RIO's desktop that GL draws into (gears -window,
 * teapot -window): what glxgears' window is elsewhere. The window keeps two
 * pictures in its connection's surface (userland/ui/firefox/src/rio_window.h,
 * displayd's REQ_SHOW); the kernel gives each as a GPU buffer, GL draws the
 * one the desktop does not show and shows it when it is finished. No pixel
 * passes a processor: the desktop, composing on the GPU, takes the same
 * memory as its picture of the window.
 *
 * The scene keeps a margin from the window's borders (Matt, 2026-12-27): the
 * pictures carry alpha, the margin is left clear, and the window's own glass
 * shows there, round corners included.
 *
 * The program must be a member of the window areas' policy entries
 * (/etc/rio/areas.d/30-windows.conf: /usr/bin/rio-gears, /usr/bin/rio-teapot). */
#ifndef RIO_GLWINDOW_H
#define RIO_GLWINDOW_H

#include <unistd.h>

#include "glbench.h"

#include <GLES2/gl2ext.h> /* after glbench.h's gl3.h: it needs GL_APIENTRY */
#include "rio_window.h"

#define GLWINDOW_ARGB8888 0x34325241 /* DRM_FORMAT_ARGB8888 */
#define GLWINDOW_MARGIN 12           /* pixels of the window's glass around the scene */

struct glwindow {
    struct rio_window *window;
    GLuint target[2]; /* the framebuffer of each picture */
    int drawing;      /* which picture GL draws now: the desktop shows the other */
    int width, height; /* the scene's size: the window's content less the margin on every side */
    volatile int closed;
};

static inline void glwindow_event(void *self, const struct rio_event *event) {
    if (event->kind == RIO_CLOSE) {
        ((struct glwindow *)self)->closed = 1;
    }
}

/* Picture `which` of the window as a framebuffer with `depth`; 0 when it cannot be. */
static inline GLuint glwindow_target(const struct glbench *b, struct glwindow *g, int which, GLuint depth) {
    void (*image_as_texture)(GLenum, GLeglImageOES) =
        (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    int32_t width = 0, height = 0;
    int dmabuf = rio_window_picture(g->window, which, &width, &height);
    const EGLAttrib attrs[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_LINUX_DRM_FOURCC_EXT, GLWINDOW_ARGB8888,
                               EGL_DMA_BUF_PLANE0_FD_EXT, dmabuf, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                               EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)rio_picture_row(width) * 4, EGL_NONE};
    EGLImage image = dmabuf >= 0 ? eglCreateImage(b->display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs)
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
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? target : 0;
}

/* Whether the program draws as fast as it can instead of a picture for each of the desktop's frames:
 * `vblank_mode=0` in the environment, the word glxgears takes for the same. In step with the desktop
 * (the default, as glxgears' is) a show waits until the desktop has taken the picture, the count is
 * the display's rate, and the desktop is not kept from the GPU; free, the count is what the GPU can
 * do, and the desktop is late with a frame in three meanwhile. */
static inline int glwindow_runs_free(void) {
    const char *mode = getenv("vblank_mode");
    return mode != NULL && strcmp(mode, "0") == 0;
}

/* A window titled `title` whose content is the benchmark's size, its first
 * picture bound to draw into. 0, or -1 with the reason on stderr. */
static inline int glwindow_open(const struct glbench *b, struct glwindow *g, const char *title) {
    GLuint depth;
    memset(g, 0, sizeof *g);
    rio_use_gpu();
    if (glwindow_runs_free()) {
        rio_shows_at_once();
    }
    rio_pictures_see_through();
    g->window = rio_window_open(b->width + 2 * GLWINDOW_MARGIN, b->height + 2 * GLWINDOW_MARGIN, title, glwindow_event, g);
    if (g->window == NULL) {
        fprintf(stderr, "glwindow: no window (a desktop there: %d; is this program in the window areas' policy?)\n",
                rio_available());
        return -1;
    }
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, b->width + 2 * GLWINDOW_MARGIN,
                          b->height + 2 * GLWINDOW_MARGIN);
    g->target[1] = glwindow_target(b, g, 1, depth);
    g->target[0] = glwindow_target(b, g, 0, depth);
    if (g->target[0] == 0 || g->target[1] == 0) {
        fprintf(stderr, "glwindow: the window's pictures are not the GPU's (0x%x)\n", eglGetError());
        return -1;
    }
    glViewport(GLWINDOW_MARGIN, GLWINDOW_MARGIN, b->width, b->height);
    g->width = b->width, g->height = b->height;
    return 0;
}

/* The frame's ground: all of the picture clear (the margin: the window's
 * glass), then the scene's rectangle black and opaque. */
static inline void glwindow_clear(const struct glwindow *g) {
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(GLWINDOW_MARGIN, GLWINDOW_MARGIN, g->width, g->height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

/* The picture just drawn is finished and shown; GL draws the other from here. */
static inline void glwindow_show(const struct glbench *b, struct glwindow *g) {
    static const int32_t all[4] = {0, 0, 0, 0};
    glbench_depth_is_done();
    glFinish();
    (void)rio_window_show(g->window, g->drawing, b->width + 2 * GLWINDOW_MARGIN, b->height + 2 * GLWINDOW_MARGIN, all);
    g->drawing ^= 1;
    glBindFramebuffer(GL_FRAMEBUFFER, g->target[g->drawing]);
}

#endif
