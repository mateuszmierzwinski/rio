/* glinfo — what glxinfo tells, for RIO (Matt, 2026-12-27: "glinfo that will
 * show glxinfo-like data: displayd status, DRI status and instructions
 * coverage by mesa"). There is no X and so no GLX; GL here is OpenGL ES
 * through EGL with no window system, and a program's pictures reach the
 * desktop as GPU buffers.
 *
 *   glinfo [-b] [-c]     -b: brief, no extension lists; -c: the EGL configurations too (glxinfo's visuals)
 *
 * It says, in glxinfo's order: the display server and the display; whether
 * rendering is direct, through which devices, and how the kernel's GPU driver
 * is; who draws (vendor, renderer, version, shading language); how much of
 * OpenGL ES Mesa covers on this GPU (each version, and for the one it stops
 * short of, which of its parts are there); the limits; the extensions. */
#include <signal.h>
#include <sys/stat.h>

#include "glbench.h"

#define LINE 512

/* The value of `key: value` in a file of such lines (/proc/display, displayd's status), or NULL. */
static const char *value_of(const char *path, const char *key, char out[LINE]) {
    FILE *f = fopen(path, "r");
    size_t n = strlen(key);
    out[0] = '\0';
    while (f != NULL && fgets(out, LINE, f) != NULL) {
        if (strncmp(out, key, n) == 0 && out[n] == ':') {
            out[strcspn(out, "\n")] = '\0';
            fclose(f);
            return out + n + 1 + strspn(out + n + 1, " ");
        }
    }
    if (f != NULL) {
        fclose(f);
    }
    return NULL;
}

/* The value of ` key=value` in the last line of a file that has it (the GPU driver's own line), or NULL. */
static const char *word_of(const char *path, const char *key, char out[LINE]) {
    static char line[4096];
    FILE *f = fopen(path, "r");
    const char *found = NULL;
    size_t n = strlen(key);
    while (f != NULL && fgets(line, sizeof line, f) != NULL) {
        const char *at = strstr(line, key);
        if (at != NULL && at[n] == '=') {
            snprintf(out, LINE, "%.*s", (int)strcspn(at + n + 1, " \n"), at + n + 1);
            found = out;
        }
    }
    if (f != NULL) {
        fclose(f);
    }
    return found;
}

static void display_server(void) {
    char pid[LINE], how[LINE], screen[LINE], wayland[LINE], output[LINE], mode[LINE], rate[LINE], monitor[LINE];
    const char *p = value_of("/run/displayd.status", "pid", pid);
    bool there = p != NULL && atoi(p) > 0 && kill(atoi(p), 0) == 0;
    printf("display server: %s\n", there ? "displayd" : "none running (displayd's status is not there, or its process is gone)");
    if (there) {
        printf("    process: %s\n", p);
        printf("    composing: %s\n", value_of("/run/displayd.status", "composing", how));
        printf("    desktop: %s\n", value_of("/run/displayd.status", "screen", screen));
        printf("    Wayland clients served: %s\n", value_of("/run/displayd.status", "wayland", wayland));
    }
    if (value_of("/proc/display", "output", output) != NULL) {
        const char *hz = value_of("/proc/display", "refresh_mhz", rate);
        printf("display: %s, %s", value_of("/proc/display", "output", output), value_of("/proc/display", "mode", mode));
        printf(" at %.3f Hz, monitor %s\n", hz != NULL ? atof(hz) / 1000.0 : 0.0, value_of("/proc/display", "monitor", monitor));
    } else {
        printf("display: not known (no /proc/display: not minikern)\n");
    }
}

static const char *node(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISCHR(st.st_mode) ? "there" : "MISSING";
}

/* Direct rendering, as glxinfo says it: here always, when there is a GPU to render with. */
static void direct_rendering(void) {
    char up[LINE], core[LINE], hz[LINE], resets[LINE];
    const char *is_up = word_of("/dev/rio-gpu", "up", up);
    bool software = strstr((const char *)glGetString(GL_RENDERER), "llvmpipe") != NULL;
    printf("direct rendering: %s\n", software ? "No (a processor draws: no GPU driver was found)"
                                              : "Yes (the program's own Vulkan driver talks to the kernel; no server in between)");
    printf("    render node /dev/dri/renderD128: %s\n", node("/dev/dri/renderD128"));
    printf("    display card /dev/dri/card1: %s\n", node("/dev/dri/card1"));
    if (is_up != NULL) {
        const char *rate = word_of("/dev/rio-gpu", "core_hz", hz);
        printf("    kernel GPU driver: %s, core %s", atoi(is_up) != 0 ? "up" : "down (it wakes with the first job)",
               word_of("/dev/rio-gpu", "core", core));
        printf(" at %.1f MHz, %s resets since boot\n", rate != NULL ? atof(rate) / 1e6 : 0.0, word_of("/dev/rio-gpu", "resets", resets));
    } else {
        printf("    kernel GPU driver: not known (no /dev/rio-gpu: not minikern, or not root)\n");
    }
    printf("    window pictures: GPU buffers shared with the display server (no copy), or none without one\n");
}

static bool has(const char *list, const char *name) {
    size_t n = strlen(name);
    for (const char *p = list; p != NULL && (p = strstr(p, name)) != NULL; p += n) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) {
            return true;
        }
    }
    return false;
}

/* What OpenGL ES 3.2 added to 3.1, as the extensions it was made of: which of them this driver has. */
static void parts_of_es32(const char *list) {
    static const char *const parts[] = {
        "GL_KHR_blend_equation_advanced", "GL_KHR_debug", "GL_KHR_robustness", "GL_KHR_texture_compression_astc_ldr",
        "GL_OES_copy_image", "GL_OES_draw_buffers_indexed", "GL_OES_draw_elements_base_vertex", "GL_OES_geometry_shader",
        "GL_OES_gpu_shader5", "GL_OES_primitive_bounding_box", "GL_OES_sample_shading", "GL_OES_sample_variables",
        "GL_OES_shader_image_atomic", "GL_OES_shader_io_blocks", "GL_OES_shader_multisample_interpolation",
        "GL_OES_tessellation_shader", "GL_OES_texture_border_clamp", "GL_OES_texture_buffer",
        "GL_OES_texture_cube_map_array", "GL_OES_texture_stencil8", "GL_OES_texture_storage_multisample_2d_array"};
    unsigned count = sizeof parts / sizeof parts[0], there = 0;
    for (unsigned i = 0; i < count; i++) {
        there += has(list, parts[i]) ? 1u : 0u;
    }
    printf("    the parts of OpenGL ES 3.2 (the extensions it was made of): %u of %u\n", there, count);
    for (unsigned i = 0; i < count; i++) {
        printf("        %-48s %s\n", parts[i], has(list, parts[i]) ? "yes" : "no");
    }
}

/* How much of OpenGL ES Mesa covers on this GPU: the versions, and the next one's parts. */
static void coverage(const char *list, int brief) {
    GLint major = 0, minor = 0, extensions = 0, formats = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
    glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &formats);
    printf("Mesa's coverage of OpenGL ES on this GPU:\n");
    for (int v = 20; v <= 32; v += v == 20 ? 10 : 1) {
        bool whole = major * 10 + minor >= v;
        printf("    OpenGL ES %d.%d: %s\n", v / 10, v % 10, whole ? "all of it" : "not all of it");
    }
    printf("    shader stages: vertex, fragment%s%s%s\n", major * 10 + minor >= 31 ? ", compute" : "",
           has(list, "GL_OES_geometry_shader") ? ", geometry" : "", has(list, "GL_OES_tessellation_shader") ? ", tessellation" : "");
    printf("    extensions: %d of OpenGL ES; compressed texture formats: %d\n", extensions, formats);
    if (!brief && major * 10 + minor < 32) {
        parts_of_es32(list);
    }
}

static EGLint config_value(EGLDisplay d, EGLConfig c, EGLint what) {
    EGLint v = 0;
    (void)eglGetConfigAttrib(d, c, what, &v);
    return v;
}

/* Every configuration the display offers, a line each: what glxinfo's table of visuals is. A program asks for
 * one by its sizes and the kind of surface it draws to; there is no window system here, so none is for a window. */
static void configurations(EGLDisplay d) {
    static EGLConfig all[256];
    EGLint n = 0;
    (void)eglGetConfigs(d, all, 256, &n);
    printf("EGL configurations (%d):\n     id  r g b a  depth stencil samples  surfaces            renders   caveat\n", n);
    for (EGLint i = 0; i < n; i++) {
        EGLint surfaces = config_value(d, all[i], EGL_SURFACE_TYPE), renders = config_value(d, all[i], EGL_RENDERABLE_TYPE);
        EGLint caveat = config_value(d, all[i], EGL_CONFIG_CAVEAT);
        printf("    %3d  %d %d %d %d  %5d %7d %7d  %s%s%s  %s%s%s  %s\n", config_value(d, all[i], EGL_CONFIG_ID),
               config_value(d, all[i], EGL_RED_SIZE), config_value(d, all[i], EGL_GREEN_SIZE),
               config_value(d, all[i], EGL_BLUE_SIZE), config_value(d, all[i], EGL_ALPHA_SIZE),
               config_value(d, all[i], EGL_DEPTH_SIZE), config_value(d, all[i], EGL_STENCIL_SIZE),
               config_value(d, all[i], EGL_SAMPLES), surfaces & EGL_WINDOW_BIT ? "window " : "       ",
               surfaces & EGL_PBUFFER_BIT ? "pbuffer " : "        ", surfaces & EGL_PIXMAP_BIT ? "pixmap" : "      ",
               renders & EGL_OPENGL_ES2_BIT ? "es2 " : "    ", renders & EGL_OPENGL_ES3_BIT ? "es3 " : "    ",
               renders & EGL_OPENGL_BIT ? "gl" : "  ", caveat == EGL_NONE ? "none" : caveat == EGL_SLOW_CONFIG ? "slow" : "non-conformant");
    }
}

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
    int brief = 0, configs = 0;
    for (int i = 1; i < argc; i++) {
        brief |= strcmp(argv[i], "-b") == 0;
        configs |= strcmp(argv[i], "-c") == 0;
    }
    display_server();
    if (glbench_open(&b, 16, 16) != 0) {
        printf("direct rendering: No (no EGL display or no OpenGL ES 3 context: nothing can draw)\n");
        return 1;
    }
    direct_rendering();
    printf("window system: none (EGL surfaceless; RIO has no X, so no GLX)\n");
    printf("EGL vendor string: %s\n", eglQueryString(b.display, EGL_VENDOR));
    printf("EGL version string: %s\n", eglQueryString(b.display, EGL_VERSION));
    printf("EGL client APIs: %s\n", eglQueryString(b.display, EGL_CLIENT_APIS));
    printf("OpenGL ES vendor string: %s\n", (const char *)glGetString(GL_VENDOR));
    printf("OpenGL ES renderer string: %s\n", (const char *)glGetString(GL_RENDERER));
    printf("OpenGL ES version string: %s\n", (const char *)glGetString(GL_VERSION));
    printf("OpenGL ES shading language version string: %s\n", (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    coverage((const char *)glGetString(GL_EXTENSIONS), brief);
    printf("limits:\n");
    limits();
    if (configs) {
        configurations(b.display);
    }
    if (!brief) {
        extensions("EGL extensions", eglQueryString(b.display, EGL_EXTENSIONS));
        extensions("OpenGL ES extensions", (const char *)glGetString(GL_EXTENSIONS));
    }
    return 0;
}
