/* glinfo — what glxinfo tells, for RIO: there is no X and so no GLX; GL here
 * is OpenGL ES through EGL with no window system. Who draws (vendor,
 * renderer, version), the shading language, the limits, and the extensions
 * of EGL and of GL.
 *
 *   glinfo [-b]      -b: brief, no extension lists */
#include "glbench.h"

static void extensions(const char *title, const char *list) {
    int n = 0;
    printf("%s:\n", title);
    for (const char *p = list; p != NULL && *p != '\0';) {
        const char *end = strchr(p, ' ');
        int len = end != NULL ? (int)(end - p) : (int)strlen(p);
        if (len > 0) {
            printf("    %.*s\n", len, p);
            n++;
        }
        p = end != NULL ? end + 1 : NULL;
    }
    printf("  (%d)\n", n);
}

static void limits(void) {
    static const struct {
        GLenum what;
        const char *name;
    } all[] = {{GL_MAX_TEXTURE_SIZE, "GL_MAX_TEXTURE_SIZE"},
               {GL_MAX_RENDERBUFFER_SIZE, "GL_MAX_RENDERBUFFER_SIZE"},
               {GL_MAX_VERTEX_ATTRIBS, "GL_MAX_VERTEX_ATTRIBS"},
               {GL_MAX_TEXTURE_IMAGE_UNITS, "GL_MAX_TEXTURE_IMAGE_UNITS"},
               {GL_MAX_DRAW_BUFFERS, "GL_MAX_DRAW_BUFFERS"},
               {GL_MAX_SAMPLES, "GL_MAX_SAMPLES"},
               {GL_MAX_3D_TEXTURE_SIZE, "GL_MAX_3D_TEXTURE_SIZE"},
               {GL_MAX_UNIFORM_BUFFER_BINDINGS, "GL_MAX_UNIFORM_BUFFER_BINDINGS"}};
    GLint dims[2] = {0, 0};
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        GLint v = 0;
        glGetIntegerv(all[i].what, &v);
        printf("    %s = %d\n", all[i].name, v);
    }
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
    printf("    GL_MAX_VIEWPORT_DIMS = %d x %d\n", dims[0], dims[1]);
}

int main(int argc, char **argv) {
    struct glbench b;
    int brief = argc > 1 && strcmp(argv[1], "-b") == 0;
    if (glbench_open(&b, 16, 16) != 0) {
        return 1;
    }
    printf("window system: none (EGL surfaceless; RIO has no X, so no GLX)\n");
    printf("EGL vendor string: %s\n", eglQueryString(b.display, EGL_VENDOR));
    printf("EGL version string: %s\n", eglQueryString(b.display, EGL_VERSION));
    printf("EGL client APIs: %s\n", eglQueryString(b.display, EGL_CLIENT_APIS));
    printf("OpenGL ES vendor string: %s\n", (const char *)glGetString(GL_VENDOR));
    printf("OpenGL ES renderer string: %s\n", (const char *)glGetString(GL_RENDERER));
    printf("OpenGL ES version string: %s\n", (const char *)glGetString(GL_VERSION));
    printf("OpenGL ES shading language version string: %s\n", (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    printf("limits:\n");
    limits();
    if (!brief) {
        extensions("EGL extensions", eglQueryString(b.display, EGL_EXTENSIONS));
        extensions("OpenGL ES extensions", (const char *)glGetString(GL_EXTENSIONS));
    }
    return 0;
}
