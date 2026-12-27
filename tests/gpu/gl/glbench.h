/* glbench — what RIO's GL benchmarks share (glinfo, gears, teapot): a GLES
 * context with no window system (EGL surfaceless: what GL on RIO is, there
 * is no X and so no GLX), a picture of its own to draw into, shaders, and
 * the frames-a-second counter that glxgears made the custom. The older tests
 * here (eglprobe, eglscanout) take their context and shaders from it too. */
#ifndef RIO_GLBENCH_H
#define RIO_GLBENCH_H

#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct glbench {
    EGLDisplay display;
    EGLContext context;
    GLuint picture, depth, target; /* a texture, its depth buffer, and the framebuffer of both */
    int width, height;
};

static inline double glbench_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* A GLES 3 context on a display that is initialised; EGL_NO_CONTEXT without. */
static inline EGLContext glbench_context(EGLDisplay d) {
    static const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    static const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLConfig config;
    EGLint n = 0;
    if (!eglChooseConfig(d, want, &config, 1, &n) || n < 1 || !eglBindAPI(EGL_OPENGL_ES_API)) {
        return EGL_NO_CONTEXT;
    }
    return eglCreateContext(d, config, EGL_NO_CONTEXT, version);
}

/* 0, or -1 with the step that failed on stderr. What GL on RIO needs said
 * in the environment is said here when nobody has (zink over the PowerVR
 * driver, no window system), so that the Menu can start these programs. */
static inline int glbench_open(struct glbench *b, int width, int height) {
    (void)setenv("PVR_I_WANT_A_BROKEN_VULKAN_DRIVER", "1", 0);
    (void)setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 0);
    (void)setenv("EGL_PLATFORM", "surfaceless", 0);
    b->display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    b->context = b->display != EGL_NO_DISPLAY && eglInitialize(b->display, NULL, NULL) ? glbench_context(b->display)
                                                                                       : EGL_NO_CONTEXT;
    if (b->context == EGL_NO_CONTEXT || !eglMakeCurrent(b->display, EGL_NO_SURFACE, EGL_NO_SURFACE, b->context)) {
        fprintf(stderr, "glbench: no EGL display or GLES 3 context (0x%x)\n", eglGetError());
        return -1;
    }
    b->width = width, b->height = height;
    return 0;
}

/* The picture the benchmark draws into, with a depth buffer. */
static inline int glbench_target(struct glbench *b) {
    glGenTextures(1, &b->picture);
    glBindTexture(GL_TEXTURE_2D, b->picture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, b->width, b->height);
    glGenRenderbuffers(1, &b->depth);
    glBindRenderbuffer(GL_RENDERBUFFER, b->depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, b->width, b->height);
    glGenFramebuffers(1, &b->target);
    glBindFramebuffer(GL_FRAMEBUFFER, b->target);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, b->picture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, b->depth);
    glViewport(0, 0, b->width, b->height);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? 0 : -1;
}

static inline GLuint glbench_shader(GLenum kind, const char *text) {
    GLuint s = glCreateShader(kind);
    GLint ok = 0;
    char log[512];
    glShaderSource(s, 1, &text, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "glbench: shader: %s\n", log);
        return 0;
    }
    return s;
}

static inline GLuint glbench_program(const char *vertex, const char *fragment) {
    GLuint p = glCreateProgram();
    glAttachShader(p, glbench_shader(GL_VERTEX_SHADER, vertex));
    glAttachShader(p, glbench_shader(GL_FRAGMENT_SHADER, fragment));
    glBindAttribLocation(p, 0, "position");
    glBindAttribLocation(p, 1, "normal");
    glLinkProgram(p);
    return p;
}

/* The depth buffer is not wanted after the frame: said before the frame ends,
 * so that the GPU need not write it out. A swap of a window's buffers says
 * the same by itself (glxgears never pays for it); a framebuffer object's
 * depth is kept unless this is said. `GLBENCH_KEEP_DEPTH=1` leaves it out. */
static inline void glbench_depth_is_done(void) {
    static const GLenum depth[] = {GL_DEPTH_ATTACHMENT};
    static int keep = -1;
    if (keep < 0) {
        keep = getenv("GLBENCH_KEEP_DEPTH") != NULL;
    }
    if (!keep) {
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, depth);
    }
}

/* A frame is done when the GPU has drawn it: glFinish waits for that, as a
 * swap of buffers that waits for the vsync would. (Until 2026-12-26 this read
 * one pixel back instead, which made every frame pay for a copy out of the
 * picture and a second wait: `GLBENCH_READBACK=1` is that way.) */
static inline void glbench_frame_done(void) {
    static int readback = -1;
    unsigned char px[4];
    if (readback < 0) {
        readback = getenv("GLBENCH_READBACK") != NULL;
    }
    glbench_depth_is_done();
    if (readback) {
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    } else {
        glFinish();
    }
}

/* The counter: every five seconds "N frames in S seconds = F FPS", as
 * glxgears prints it; returns 1 when `seconds` are over (0: never). */
struct glbench_count {
    double from, last;
    int frames, total;
};

static inline int glbench_count(struct glbench_count *c, const char *name, double seconds) {
    double now = glbench_now();
    if (c->from == 0) {
        c->from = c->last = now;
    }
    c->frames++, c->total++;
    if (now - c->last >= 5.0) {
        printf("%s: %d frames in %.1f seconds = %.3f FPS\n", name, c->frames, now - c->last, c->frames / (now - c->last));
        fflush(stdout);
        c->last = now, c->frames = 0;
    }
    if (seconds > 0 && now - c->from >= seconds) {
        printf("%s: %d frames in %.1f seconds = %.3f FPS in all\n", name, c->total, now - c->from,
               c->total / (now - c->from));
        return 1;
    }
    return 0;
}

/* The picture as a PPM file, to look at what was drawn. */
static inline int glbench_save(const struct glbench *b, const char *path) {
    unsigned char *px = malloc((size_t)b->width * b->height * 4u);
    FILE *f = px != NULL ? fopen(path, "wb") : NULL;
    if (f == NULL) {
        free(px);
        return -1;
    }
    glReadPixels(0, 0, b->width, b->height, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fprintf(f, "P6\n%d %d\n255\n", b->width, b->height);
    for (int y = b->height - 1; y >= 0; y--) {
        for (int x = 0; x < b->width; x++) {
            fwrite(px + ((size_t)y * b->width + x) * 4u, 1, 3, f);
        }
    }
    fclose(f);
    free(px);
    return 0;
}

#endif
