/* glscene — what RIO's lit-mesh benchmarks share (gears, teapot): meshes of
 * positions and normals, 4x4 matrices, one lit shader pair, the options and
 * the loop that counts frames. Over glbench.h. */
#ifndef RIO_GLSCENE_H
#define RIO_GLSCENE_H

#include <math.h>

#include "glbench.h"
#include "glwindow.h"

#define PI 3.14159265358979323846f
#define MOST_VERTICES 24000

struct mesh {
    GLuint buffer;
    int vertices;
};

static float scratch[MOST_VERTICES * 6];
static int scratch_n;

/* One more corner of the mesh being made: where it is and which way it faces. */
static inline void vertex(float x, float y, float z, float nx, float ny, float nz) {
    float *v = &scratch[scratch_n++ * 6];
    v[0] = x, v[1] = y, v[2] = z, v[3] = nx, v[4] = ny, v[5] = nz;
}

/* What was made since `scratch_n = 0`, as a buffer of the GPU's. */
static inline void glscene_upload(struct mesh *m) {
    m->vertices = scratch_n;
    glGenBuffers(1, &m->buffer);
    glBindBuffer(GL_ARRAY_BUFFER, m->buffer);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 6u * (size_t)scratch_n), scratch, GL_STATIC_DRAW);
}

/* 4x4 matrices, column-major as GL takes them. */
static inline void multiply(float out[16], const float a[16], const float b[16]) {
    float r[16];
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            r[c * 4 + row] = a[row] * b[c * 4] + a[4 + row] * b[c * 4 + 1] + a[8 + row] * b[c * 4 + 2] +
                             a[12 + row] * b[c * 4 + 3];
        }
    }
    memcpy(out, r, sizeof r);
}

static inline void identity(float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1;
}

static inline void translate(float m[16], float x, float y, float z) {
    float t[16];
    identity(t);
    t[12] = x, t[13] = y, t[14] = z;
    multiply(m, m, t);
}

/* Turned by `degrees` about x (axis 0), y (1) or z (2). */
static inline void rotate(float m[16], float degrees, int axis) {
    float r[16], c = cosf(degrees * PI / 180), s = sinf(degrees * PI / 180);
    int a = (axis + 1) % 3, b = (axis + 2) % 3;
    identity(r);
    r[a * 4 + a] = c, r[b * 4 + b] = c, r[a * 4 + b] = s, r[b * 4 + a] = -s;
    multiply(m, m, r);
}

static inline void frustum(float m[16], float half_w, float half_h, float near, float far) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = near / half_w, m[5] = near / half_h;
    m[10] = -(far + near) / (far - near), m[11] = -1, m[14] = -2 * far * near / (far - near);
}

static const char *glscene_vertex_text =
    "#version 300 es\n"
    "in vec3 position; in vec3 normal; uniform mat4 view_model; uniform mat4 projection; out vec3 n;\n"
    "void main() { n = mat3(view_model) * normal; gl_Position = projection * view_model * vec4(position, 1.0); }\n";
static const char *glscene_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec3 n; uniform vec3 colour; out vec4 o;\n"
    "void main() { float l = max(dot(normalize(n), normalize(vec3(5.0, 5.0, 10.0))), 0.0);\n"
    "  o = vec4(colour * (0.2 + 0.8 * l), 1.0); }\n";

struct glscene {
    GLuint program;
    GLint view_model, projection, colour;
};

struct glscene_options {
    int width, height;
    double seconds;
    const char *ppm;
    float angle; /* -angle d: every frame at d degrees, so that two runs draw the same picture */
    int still;
    int empty; /* -empty: the picture is cleared and nothing drawn: what a frame costs before its first triangle */
    int window; /* -window: drawn into a window on the desktop (glwindow.h), until the time is up or it is closed */
};

static struct glwindow glscene_window; /* the window of -window */

/* [-size w h] [-seconds n] [-ppm file] [-empty] [-angle d] [-window]; 1280x720 for 20 seconds without
 * (a window: 640x400, and -seconds 0 is until it is closed). */
static inline struct glscene_options glscene_options(int argc, char **argv) {
    struct glscene_options o = {1280, 720, 20, NULL, 0, 0, 0, 0};
    int sized = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-size") == 0 && i + 2 < argc) {
            o.width = atoi(argv[++i]), o.height = atoi(argv[++i]), sized = 1;
        } else if (strcmp(argv[i], "-seconds") == 0 && i + 1 < argc) {
            o.seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "-ppm") == 0 && i + 1 < argc) {
            o.ppm = argv[++i];
        } else if (strcmp(argv[i], "-angle") == 0 && i + 1 < argc) {
            o.angle = (float)atof(argv[++i]), o.still = 1;
        } else if (strcmp(argv[i], "-empty") == 0) {
            o.empty = 1;
        } else if (strcmp(argv[i], "-window") == 0) {
            o.window = 1;
        }
    }
    if (o.window && !sized) {
        o.width = 640, o.height = 400;
    }
    return o;
}

/* The context, the picture to draw into and the lit program in use, with a
 * view that is as wide as the picture; says who draws. 0, or -1. */
static inline int glscene_begin(struct glscene *s, struct glbench *b, const struct glscene_options *o, const char *name) {
    float project[16];
    if (glbench_open(b, o->width, o->height) != 0 ||
        (o->window ? glwindow_open(b, &glscene_window, name) : glbench_target(b)) != 0) {
        return -1;
    }
    printf("%s: %s, %s, %dx%d\n", name, (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION),
           o->width, o->height);
    s->program = glbench_program(glscene_vertex_text, glscene_fragment_text);
    glUseProgram(s->program);
    s->view_model = glGetUniformLocation(s->program, "view_model");
    s->projection = glGetUniformLocation(s->program, "projection");
    s->colour = glGetUniformLocation(s->program, "colour");
    frustum(project, 1.0f, (float)o->height / (float)o->width, 5.0f, 60.0f);
    if (o->window) {
        project[5] = -project[5]; /* a window's first row is its top; GL's is the bottom */
        glFrontFace(GL_CW);       /* and a mirrored triangle turns the other way */
    }
    glUniformMatrix4fv(s->projection, 1, GL_FALSE, project);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnable(GL_DEPTH_TEST);
    return 0;
}

static inline void glscene_clear(void) {
    if (glscene_window.window != NULL) {
        glwindow_clear(&glscene_window);
        return;
    }
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

/* One mesh, placed by `view_model`, in one colour. */
static inline void glscene_draw(const struct glscene *s, const struct mesh *m, const float view_model[16],
                                const float colour[3]) {
    glUniformMatrix4fv(s->view_model, 1, GL_FALSE, view_model);
    glUniform3fv(s->colour, 1, colour);
    glBindBuffer(GL_ARRAY_BUFFER, m->buffer);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)(3 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, m->vertices);
}

/* Frames until the time is up, each drawn by `draw` at 70 degrees a second and
 * counted; then the last picture saved when asked. The program's exit code. */
static inline int glscene_run(const struct glbench *b, const struct glscene_options *o, const char *name,
                              void (*draw)(void *scene, float angle), void *scene) {
    struct glbench_count count = {0};
    double from = glbench_now();
    do {
        if (o->empty) {
            glscene_clear();
        } else {
            draw(scene, o->still ? o->angle : (float)((glbench_now() - from) * 70.0));
        }
        if (o->window) {
            glwindow_show(b, &glscene_window);
        } else {
            glbench_frame_done();
        }
    } while (!glbench_count(&count, name, o->seconds) && !glscene_window.closed);
    if (o->window) {
        rio_window_close(glscene_window.window);
    }
    return o->ppm != NULL ? glbench_save(b, o->ppm) : 0;
}

#endif
