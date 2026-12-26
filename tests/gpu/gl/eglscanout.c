/* eglscanout — OpenGL ES drawing straight into a buffer the display can
 * show: a dumb buffer of the display card, shared with the GPU as a dma-buf
 * and bound as the colour target of a framebuffer object. No pixel is read
 * back through GL: the picture is looked at in the card's own mapping.
 *
 *   eglscanout [frames [width height [rows-before [area]]]]
 *
 * With an area's name the buffer is a part of that named area (as a window's
 * picture is a part of its program's surface): the kernel gives the part as
 * a dma-buf (NAMEDAREA_IOC_GPU_PART), the GPU draws into it, and the
 * program reads it through the area's ordinary mapping once the range was
 * made fresh (NAMEDAREA_IOC_FRESH). Then rows-before is in pages, and the
 * time to make a frame fresh and copy it out is printed too: what a display
 * server pays to compose it.
 *
 * With rows-before, the picture is that many rows into a taller buffer (the
 * import names an offset), as a window's buffer lies inside a larger area;
 * the rows before it must stay as they were.
 *
 * Prints the time a frame takes (drawn and finished) and three pixels of
 * the buffer; exit 0 when the picture is the one drawn. This is the path a
 * window whose content the GPU draws would take (plan E2.3, E2.4). */
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <GLES2/gl2ext.h> /* after gl3.h: it needs GL_APIENTRY */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

struct create_dumb {
    uint32_t height, width, bpp, flags, handle, pitch;
    uint64_t size;
};
struct map_dumb {
    uint32_t handle, pad;
    uint64_t offset;
};
struct prime {
    uint32_t handle, flags;
    int32_t fd;
};
#define CREATE_DUMB _IOWR('d', 0xb2, struct create_dumb)
#define MAP_DUMB _IOWR('d', 0xb3, struct map_dumb)
#define PRIME_TO_FD _IOWR('d', 0x2d, struct prime)
struct card_res {
    uint64_t ptrs[4];
    uint32_t counts[4], limits[4];
};
#define GETRESOURCES _IOWR('d', 0xa0, struct card_res)
struct area_range {
    uint64_t offset, bytes;
};
#define AREA_GPU_PART 0x40104101u /* kernel/namedarea.h */
#define AREA_FRESH 0x40104102u
#define FOURCC_XRGB8888 0x34325258 /* 'XR24' */

static const char *vertex_text = "#version 300 es\nin vec2 at; in vec3 colour; out vec3 c;\n"
                                 "void main() { gl_Position = vec4(at, 0.0, 1.0); c = colour; }\n";
static const char *fragment_text = "#version 300 es\nprecision mediump float; in vec3 c; out vec4 o;\n"
                                   "void main() { o = vec4(c, 1.0); }\n";
static const float corners[] = {-0.8f, -0.8f, 1, 0, 0, 0.8f, -0.8f, 0, 1, 0, 0.0f, 0.8f, 0, 0, 1};

struct shown {
    int card, dmabuf;
    uint32_t width, height, pitch, before; /* before: rows of the buffer ahead of the picture */
    const uint32_t *map;
    int area;              /* the named area's descriptor, -1 with the card's buffer */
    struct area_range part; /* the picture's place in it */
};

static int fail(const char *what) {
    fprintf(stderr, "eglscanout: %s failed (%s; EGL 0x%x, GL 0x%x)\n", what, strerror(errno), eglGetError(), glGetError());
    return 1;
}

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

/* The first card that has display resources (the GPU's own has none). */
static int open_display(void) {
    char name[32];
    for (int i = 0; i < 8; i++) {
        struct card_res r = {0};
        int fd;
        snprintf(name, sizeof name, "/dev/dri/card%d", i);
        fd = open(name, O_RDWR | O_CLOEXEC);
        if (fd >= 0 && ioctl(fd, GETRESOURCES, &r) == 0) {
            return fd;
        }
        if (fd >= 0) {
            close(fd);
        }
    }
    return -1;
}

/* A buffer of the display card's, mapped to look at and shared as a dma-buf. */
static int a_display_buffer(struct shown *s) {
    struct create_dumb c = {.height = s->height + s->before, .width = s->width, .bpp = 32};
    struct map_dumb m = {0};
    struct prime p = {.flags = O_CLOEXEC | O_RDWR};
    void *map;
    s->card = open_display();
    if (s->card < 0 || ioctl(s->card, CREATE_DUMB, &c) != 0) {
        return 1;
    }
    m.handle = p.handle = c.handle;
    if (ioctl(s->card, MAP_DUMB, &m) != 0 || ioctl(s->card, PRIME_TO_FD, &p) != 0) {
        return 1;
    }
    map = mmap(NULL, c.size, PROT_READ, MAP_SHARED, s->card, (off_t)m.offset);
    s->map = map, s->pitch = c.pitch, s->dmabuf = p.fd;
    return map == MAP_FAILED;
}

/* A part of a named area, mapped as the area is and given as a dma-buf. */
static int an_area_part(struct shown *s, const char *name) {
    char path[160];
    uint64_t bytes = ((uint64_t)s->width * 4u * s->height + 4095u) & ~4095ull;
    void *map;
    snprintf(path, sizeof path, "/dev/area/%s", name);
    s->area = open(path, O_RDWR | O_CLOEXEC);
    s->part = (struct area_range){(uint64_t)s->before * 4096u, bytes};
    if (s->area < 0) {
        return 1;
    }
    map = mmap(NULL, s->part.offset + bytes, PROT_READ, MAP_SHARED, s->area, 0);
    s->dmabuf = ioctl(s->area, AREA_GPU_PART, &s->part);
    s->map = (const uint32_t *)((const char *)map + s->part.offset), s->pitch = s->width * 4u, s->before = 0;
    return map == MAP_FAILED || s->dmabuf < 0;
}

/* What composing costs: the range made fresh, and the picture copied out. */
static void time_the_reading(const struct shown *s, int frames) {
    static uint32_t out[1920 * 1080];
    uint64_t bytes = (uint64_t)s->pitch * s->height;
    double began = now_ms(), fresh;
    for (int i = 0; i < frames; i++) {
        (void)ioctl(s->area, AREA_FRESH, &s->part);
    }
    fresh = (now_ms() - began) / frames;
    began = now_ms();
    for (int i = 0; i < frames && bytes <= sizeof out; i++) {
        (void)ioctl(s->area, AREA_FRESH, &s->part);
        memcpy(out, s->map, bytes);
    }
    printf("eglscanout: made fresh in %.2f ms, fresh and copied out in %.2f ms\n", fresh, (now_ms() - began) / frames);
}

static EGLContext a_context(EGLDisplay d) {
    static const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    static const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLConfig config;
    EGLint n = 0;
    if (!eglChooseConfig(d, want, &config, 1, &n) || n < 1 || !eglBindAPI(EGL_OPENGL_ES_API)) {
        return EGL_NO_CONTEXT;
    }
    return eglCreateContext(d, config, EGL_NO_CONTEXT, version);
}

/* The buffer as the colour target of the framebuffer object drawn into. */
static int draw_into(EGLDisplay d, const struct shown *s) {
    const EGLAttrib attrs[] = {EGL_WIDTH, (EGLAttrib)s->width, EGL_HEIGHT, (EGLAttrib)s->height,
                               EGL_LINUX_DRM_FOURCC_EXT, FOURCC_XRGB8888, EGL_DMA_BUF_PLANE0_FD_EXT, s->dmabuf,
                               EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLAttrib)((uint64_t)s->before * s->pitch),
                               EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)s->pitch,
                               EGL_NONE};
    EGLImage image = eglCreateImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
    void (*image_as_texture)(GLenum, GLeglImageOES) =
        (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES"); /* not in libGLESv2's exports */
    GLuint texture, target;
    if (image == EGL_NO_IMAGE || image_as_texture == NULL) {
        return 1;
    }
    glGenTextures(1, &texture), glBindTexture(GL_TEXTURE_2D, texture);
    image_as_texture(GL_TEXTURE_2D, (GLeglImageOES)image);
    glGenFramebuffers(1, &target), glBindFramebuffer(GL_FRAMEBUFFER, target);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glViewport(0, 0, (GLsizei)s->width, (GLsizei)s->height);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
}

static GLuint a_shader(GLenum kind, const char *text) {
    GLuint s = glCreateShader(kind);
    GLint ok = 0;
    glShaderSource(s, 1, &text, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0;
}

static int a_triangle(void) {
    GLuint p = glCreateProgram(), v = a_shader(GL_VERTEX_SHADER, vertex_text), f = a_shader(GL_FRAGMENT_SHADER, fragment_text);
    GLuint buffer;
    GLint ok = 0;
    glAttachShader(p, v), glAttachShader(p, f);
    glBindAttribLocation(p, 0, "at"), glBindAttribLocation(p, 1, "colour");
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glUseProgram(p);
    glGenBuffers(1, &buffer), glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1), glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(2 * sizeof(float)));
    return v != 0 && f != 0 && ok ? 0 : 1;
}

/* The picture as the display would show it: a grey ground (51), colour in
 * the middle. Which row is the top is the driver's to say, so both corners
 * are looked at. */
static int judge(const struct shown *s) {
    const uint32_t *picture = s->map + (uint64_t)s->before * (s->pitch / 4u);
    uint32_t first = picture[0], last = picture[(uint64_t)(s->height - 1u) * (s->pitch / 4u)];
    uint32_t middle = picture[(uint64_t)(s->height / 2u) * (s->pitch / 4u) + s->width / 2u];
    uint32_t ahead = s->before != 0 ? s->map[(uint64_t)(s->before - 1u) * (s->pitch / 4u)] : 0u;
    printf("eglscanout: first %08x, last row %08x, middle %08x, the row before %08x\n", first, last, middle, ahead);
    return (first & 0xffffffu) == 0x333333u && (last & 0xffffffu) == 0x333333u && (middle & 0xffffffu) != 0x333333u &&
                   ahead == 0u
               ? 0
               : 1;
}

int main(int argc, char **argv) {
    int frames = argc > 1 ? atoi(argv[1]) : 1;
    struct shown s = {.width = argc > 3 ? (uint32_t)atoi(argv[2]) : 256u,
                      .height = argc > 3 ? (uint32_t)atoi(argv[3]) : 256u,
                      .before = argc > 4 ? (uint32_t)atoi(argv[4]) : 0u};
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLContext c;
    double began;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) {
        return fail("the display");
    }
    c = a_context(d);
    if (c == EGL_NO_CONTEXT || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
        return fail("the context");
    }
    s.area = -1;
    if ((argc > 5 ? an_area_part(&s, argv[5]) : a_display_buffer(&s)) != 0) {
        return fail(argc > 5 ? "the area's part" : "the card's buffer");
    }
    if (draw_into(d, &s) != 0) {
        return fail("the buffer as a target");
    }
    if (a_triangle() != 0) {
        return fail("the scene");
    }
    began = now_ms();
    for (int i = 0; i < frames; i++) {
        glClearColor(0.2f, 0.2f, 0.2f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFinish();
    }
    printf("eglscanout: %d frame(s) of %u x %u into the display's buffer, %.2f ms each\n", frames, s.width, s.height,
           (now_ms() - began) / frames);
    if (s.area >= 0) {
        time_the_reading(&s, frames);
    }
    return judge(&s);
}
