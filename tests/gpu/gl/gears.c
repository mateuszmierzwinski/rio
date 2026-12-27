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
#include "glscene.h"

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
    glscene_upload(&m);
    return m;
}

struct scene {
    struct glscene lit;
    struct mesh gear[3];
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
    glscene_draw(&s->lit, &s->gear[which], m, colours[which]);
}

static void draw(void *scene, float angle) {
    const struct scene *s = scene;
    glscene_clear();
    draw_gear(s, 0, -3.0f, -2.0f, angle);
    draw_gear(s, 1, 3.1f, -2.0f, -2 * angle - 9);
    draw_gear(s, 2, -3.1f, 4.2f, -2 * angle - 25);
}

int main(int argc, char **argv) {
    struct glbench b;
    struct scene s;
    struct glscene_options o = glscene_options(argc, argv);
    if (glscene_begin(&s.lit, &b, &o, "gears") != 0) {
        return 1;
    }
    glEnable(GL_CULL_FACE);
    s.gear[0] = gear(1.0f, 4.0f, 1.0f, 20, 0.7f);
    s.gear[1] = gear(0.5f, 2.0f, 2.0f, 10, 0.7f);
    s.gear[2] = gear(1.3f, 2.0f, 0.5f, 10, 0.7f);
    return glscene_run(&b, &o, "gears", draw, &s);
}
