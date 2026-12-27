/* gears — the three turning gears every GL stack is first measured with
 * (glxgears, es2gears), for RIO: OpenGL ES 3 through EGL with no window
 * system, drawn into a picture of its own, the frames counted as glxgears
 * counts them. The gears' meshes are made here.
 *
 *   gears [-size w h] [-seconds n] [-ppm file]
 *
 * It measures what glxgears measures: how fast the stack turns three lit
 * gears out, the driver's work a frame included. Little of the picture is
 * covered, so it says more about the driver's cost a frame than about the
 * GPU's cost a pixel (tests/gpu/gl/README.md). */
#include <math.h>

#include "glbench.h"

#define PI 3.14159265358979323846f
#define MOST_VERTICES 20000

struct mesh {
    GLuint buffer;
    int vertices;
};

static float scratch[MOST_VERTICES * 6];
static int scratch_n;

static void vertex(float x, float y, float z, float nx, float ny, float nz) {
    float *v = &scratch[scratch_n++ * 6];
    v[0] = x, v[1] = y, v[2] = z, v[3] = nx, v[4] = ny, v[5] = nz;
}

/* A flat four-cornered face as two triangles, one normal. */
static void face(const float c[4][3], float nx, float ny, float nz) {
    static const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; i++) {
        vertex(c[order[i]][0], c[order[i]][1], c[order[i]][2], nx, ny, nz);
    }
}

/* A strip of the gear's rim between two angles at two radii, facing outward. */
static void rim(float r0, float a0, float r1, float a1, float half) {
    float x0 = r0 * cosf(a0), y0 = r0 * sinf(a0), x1 = r1 * cosf(a1), y1 = r1 * sinf(a1);
    float nx = y1 - y0, ny = -(x1 - x0), len = sqrtf(nx * nx + ny * ny);
    const float c[4][3] = {{x0, y0, -half}, {x1, y1, -half}, {x1, y1, half}, {x0, y0, half}};
    face(c, nx / len, ny / len, 0);
}

/* One side of the gear between two angles: the ring, and the tooth on it. */
static void side(float inner, float root, float tip, float a, float da, float z) {
    float n = z > 0 ? 1.0f : -1.0f;
    const float ring[4][3] = {{inner * cosf(a), inner * sinf(a), z},
                              {root * cosf(a), root * sinf(a), z},
                              {root * cosf(a + 4 * da), root * sinf(a + 4 * da), z},
                              {inner * cosf(a + 4 * da), inner * sinf(a + 4 * da), z}};
    const float tooth[4][3] = {{root * cosf(a), root * sinf(a), z},
                               {tip * cosf(a + da), tip * sinf(a + da), z},
                               {tip * cosf(a + 2 * da), tip * sinf(a + 2 * da), z},
                               {root * cosf(a + 3 * da), root * sinf(a + 3 * da), z}};
    face(ring, 0, 0, n);
    face(tooth, 0, 0, n);
}

/* A gear: a ring with `teeth` teeth, `width` thick. */
static struct mesh gear(float inner, float outer, float width, int teeth, float depth) {
    struct mesh m;
    float root = outer - depth / 2, tip = outer + depth / 2, da = 2 * PI / (float)teeth / 4, half = width / 2;
    scratch_n = 0;
    for (int i = 0; i < teeth; i++) {
        float a = (float)i * 2 * PI / (float)teeth;
        side(inner, root, tip, a, da, half);
        side(inner, root, tip, a, da, -half);
        rim(root, a, tip, a + da, half);
        rim(tip, a + da, tip, a + 2 * da, half);
        rim(tip, a + 2 * da, root, a + 3 * da, half);
        rim(root, a + 3 * da, root, a + 4 * da, half);
        rim(inner, a + 4 * da, inner, a, half); /* the hole, facing its middle */
    }
    m.vertices = scratch_n;
    glGenBuffers(1, &m.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, m.buffer);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 6u * (size_t)scratch_n), scratch, GL_STATIC_DRAW);
    return m;
}

/* 4x4 matrices, column-major as GL takes them. */
static void multiply(float out[16], const float a[16], const float b[16]) {
    float r[16];
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            r[c * 4 + row] = a[row] * b[c * 4] + a[4 + row] * b[c * 4 + 1] + a[8 + row] * b[c * 4 + 2] +
                             a[12 + row] * b[c * 4 + 3];
        }
    }
    memcpy(out, r, sizeof r);
}

static void identity(float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1;
}

static void translate(float m[16], float x, float y, float z) {
    float t[16];
    identity(t);
    t[12] = x, t[13] = y, t[14] = z;
    multiply(m, m, t);
}

/* Turned by `degrees` about x (axis 0), y (1) or z (2). */
static void rotate(float m[16], float degrees, int axis) {
    float r[16], c = cosf(degrees * PI / 180), s = sinf(degrees * PI / 180);
    int a = (axis + 1) % 3, b = (axis + 2) % 3;
    identity(r);
    r[a * 4 + a] = c, r[b * 4 + b] = c, r[a * 4 + b] = s, r[b * 4 + a] = -s;
    multiply(m, m, r);
}

static void frustum(float m[16], float half_w, float half_h, float near, float far) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = near / half_w, m[5] = near / half_h;
    m[10] = -(far + near) / (far - near), m[11] = -1, m[14] = -2 * far * near / (far - near);
}

static const char *vertex_text =
    "#version 300 es\n"
    "in vec3 position; in vec3 normal; uniform mat4 view_model; uniform mat4 projection; out vec3 n;\n"
    "void main() { n = mat3(view_model) * normal; gl_Position = projection * view_model * vec4(position, 1.0); }\n";
static const char *fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec3 n; uniform vec3 colour; out vec4 o;\n"
    "void main() { float l = max(dot(normalize(n), normalize(vec3(5.0, 5.0, 10.0))), 0.0);\n"
    "  o = vec4(colour * (0.2 + 0.8 * l), 1.0); }\n";

struct scene {
    struct mesh gear[3];
    GLuint program;
    GLint view_model, projection, colour;
    float project[16];
};

static void draw_gear(const struct scene *s, int which, float x, float y, float angle) {
    static const float colours[3][3] = {{0.8f, 0.1f, 0.0f}, {0.0f, 0.8f, 0.2f}, {0.2f, 0.2f, 1.0f}};
    float m[16];
    identity(m);
    translate(m, 0, 0, -40);
    rotate(m, 20, 0);
    rotate(m, 30, 1);
    translate(m, x, y, 0);
    rotate(m, angle, 2);
    glUniformMatrix4fv(s->view_model, 1, GL_FALSE, m);
    glUniform3fv(s->colour, 1, colours[which]);
    glBindBuffer(GL_ARRAY_BUFFER, s->gear[which].buffer);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)(3 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, s->gear[which].vertices);
}

static void draw(const struct scene *s, float angle) {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    draw_gear(s, 0, -3.0f, -2.0f, angle);
    draw_gear(s, 1, 3.1f, -2.0f, -2 * angle - 9);
    draw_gear(s, 2, -3.1f, 4.2f, -2 * angle - 25);
}

static void make_scene(struct scene *s, const struct glbench *b) {
    float h = (float)b->height / (float)b->width;
    s->gear[0] = gear(1.0f, 4.0f, 1.0f, 20, 0.7f);
    s->gear[1] = gear(0.5f, 2.0f, 2.0f, 10, 0.7f);
    s->gear[2] = gear(1.3f, 2.0f, 0.5f, 10, 0.7f);
    s->program = glbench_program(vertex_text, fragment_text);
    glUseProgram(s->program);
    s->view_model = glGetUniformLocation(s->program, "view_model");
    s->projection = glGetUniformLocation(s->program, "projection");
    s->colour = glGetUniformLocation(s->program, "colour");
    frustum(s->project, 1.0f, h, 5.0f, 60.0f);
    glUniformMatrix4fv(s->projection, 1, GL_FALSE, s->project);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
}

int main(int argc, char **argv) {
    struct glbench b;
    struct glbench_count count = {0};
    struct scene s;
    int width = 1280, height = 720;
    double seconds = 20, from;
    const char *ppm = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-size") == 0 && i + 2 < argc) {
            width = atoi(argv[++i]), height = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-seconds") == 0 && i + 1 < argc) {
            seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "-ppm") == 0 && i + 1 < argc) {
            ppm = argv[++i];
        }
    }
    if (glbench_open(&b, width, height) != 0 || glbench_target(&b) != 0) {
        return 1;
    }
    printf("gears: %s, %s, %dx%d\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION),
           width, height);
    make_scene(&s, &b);
    from = glbench_now();
    do {
        draw(&s, (float)((glbench_now() - from) * 70.0));
        glbench_frame_done();
    } while (!glbench_count(&count, "gears", seconds));
    return ppm != NULL ? glbench_save(&b, ppm) : 0;
}
