/* eglprobe: OpenGL ES through Zink on the GPU, drawn offscreen (plan E2.4).
 *
 * A surfaceless EGL display, an ES 3 context, a 256x256 texture as the
 * target, one triangle with a colour at each corner, and the pixels read
 * back. Prints the driver's name and version, a checksum of the picture and
 * three pixels; exit 0 when the middle of the triangle is drawn and a corner
 * of the picture is the clear colour. `eglprobe <frames> [width height]`
 * draws that many, of that size (256 x 256 without), and says how long a
 * frame took with the read-back and without. */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define SIDE 256
#define MOST_PIXELS (1920 * 1080)

static const char *vertex_text = "#version 300 es\n"
                                 "in vec2 at; in vec3 colour; out vec3 c;\n"
                                 "void main() { c = colour; gl_Position = vec4(at, 0.0, 1.0); }\n";
static const char *fragment_text = "#version 300 es\n"
                                   "precision mediump float; in vec3 c; out vec4 o;\n"
                                   "void main() { o = vec4(c, 1.0); }\n";
static const float corners[] = {-0.8f, -0.8f, 1, 0, 0, 0.8f, -0.8f, 0, 1, 0, 0.0f, 0.8f, 0, 0, 1};
static uint8_t pixels[MOST_PIXELS * 4];
static int width = SIDE, height = SIDE;

static int fail(const char *what) {
    printf("eglprobe: %s failed (EGL 0x%x, GL 0x%x)\n", what, (unsigned)eglGetError(), (unsigned)glGetError());
    return 1;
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

static GLuint a_shader(GLenum kind, const char *text) {
    GLuint s = glCreateShader(kind);
    GLint ok = 0;
    glShaderSource(s, 1, &text, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0;
}

/* The program, the triangle's corners and a texture to draw into. */
static int set_the_scene(void) {
    GLuint p = glCreateProgram(), v = a_shader(GL_VERTEX_SHADER, vertex_text), f = a_shader(GL_FRAGMENT_SHADER, fragment_text);
    GLuint buffer, target, texture;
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
    glGenTextures(1, &texture), glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &target), glBindFramebuffer(GL_FRAMEBUFFER, target);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glViewport(0, 0, width, height);
    return v != 0 && f != 0 && ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? 0 : 1;
}

static void a_frame(float grey, int read_back) {
    glClearColor(grey, grey, grey, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (read_back) {
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    } else {
        glFinish();
    }
}

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static int judge(void) {
    const uint8_t *middle = pixels + (height / 2 * width + width / 2) * 4, *corner = pixels;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < (uint32_t)(width * height * 4); i++) {
        sum = sum * 31u + pixels[i];
    }
    printf("eglprobe: checksum %08x, middle %u %u %u, corner %u %u %u\n", sum, middle[0], middle[1], middle[2],
           corner[0], corner[1], corner[2]);
    return middle[0] + middle[1] + middle[2] > 200 && corner[0] == 51 && corner[1] == 51 && corner[2] == 51 ? 0 : 1;
}

int main(int argc, char **argv) {
    int frames = argc > 1 ? atoi(argv[1]) : 1;
    double drawn;
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLContext c;
    double began;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) {
        return fail("the display");
    }
    if (argc > 3 && atoi(argv[2]) > 0 && atoi(argv[3]) > 0 && atoi(argv[2]) * atoi(argv[3]) <= MOST_PIXELS) {
        width = atoi(argv[2]), height = atoi(argv[3]);
    }
    c = a_context(d);
    if (c == EGL_NO_CONTEXT || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
        return fail("the context");
    }
    printf("eglprobe: %s | %s | %s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));
    if (set_the_scene() != 0) {
        return fail("the scene");
    }
    began = now_ms();
    for (int i = 0; i < frames; i++) {
        a_frame(0.2f, 0);
    }
    drawn = (now_ms() - began) / frames;
    began = now_ms();
    for (int i = 0; i < frames; i++) {
        a_frame(0.2f, 1);
    }
    printf("eglprobe: %d frame(s) of %d x %d, %.2f ms each drawn, %.2f ms with the read-back\n", frames, width, height,
           drawn, (now_ms() - began) / frames);
    return judge();
}
