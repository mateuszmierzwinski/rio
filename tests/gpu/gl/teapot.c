/* teapot — the Utah teapot, lit and turning, with the frames counted as
 * glxgears counts them: the other picture GL stacks are measured with. For
 * RIO: OpenGL ES 3 through EGL with no window system.
 *
 *   teapot [-size w h] [-seconds n] [-ppm file]
 *
 * 32 Bezier patches cut into 6,400 triangles (gears has about 1,500), and
 * more of the picture covered: it weighs the GPU a little more than gears
 * does. The patches are freeglut's (teapot_data.h, its notice kept). */
#include "glscene.h"
#include "teapot_data.h"

#define CUTS 10 /* each patch is CUTS x CUTS four-cornered pieces */
#define WHOLE_PATCHES 6 /* rim, body, lid, bottom: in all four quarters; handle and spout: mirrored */

struct corner {
    float at[3], facing[3];
};

/* The four weights of a cubic Bezier curve at t, or of its slope. */
static void weights(float w[4], float t, int slope) {
    float u = 1 - t;
    if (slope) {
        w[0] = -3 * u * u, w[1] = 3 * u * u - 6 * u * t, w[2] = 6 * u * t - 3 * t * t, w[3] = 3 * t * t;
    } else {
        w[0] = u * u * u, w[1] = 3 * u * u * t, w[2] = 3 * u * t * t, w[3] = t * t * t;
    }
}

/* The control points' sum under the weights `wu` along one way and `wv` along the other. */
static void weighed(float out[3], const int patch[16], const float wu[4], const float wv[4]) {
    out[0] = out[1] = out[2] = 0;
    for (int i = 0; i < 16; i++) {
        for (int k = 0; k < 3; k++) {
            out[k] += wu[i / 4] * wv[i % 4] * cpdata_teapot[patch[i]][k];
        }
    }
}

/* Where the patch is at (u, v) and which way it faces: across its two slopes.
 * Where the slopes vanish (the middle of the lid and of the bottom) it faces up or down. */
static struct corner corner_at(const int patch[16], float u, float v) {
    struct corner c;
    float pu[4], pv[4], du[4], dv[4], along_u[3], along_v[3], length;
    weights(pu, u, 0), weights(pv, v, 0), weights(du, u, 1), weights(dv, v, 1);
    weighed(c.at, patch, pu, pv);
    weighed(along_u, patch, du, pv);
    weighed(along_v, patch, pu, dv);
    c.facing[0] = along_v[1] * along_u[2] - along_v[2] * along_u[1];
    c.facing[1] = along_v[2] * along_u[0] - along_v[0] * along_u[2];
    c.facing[2] = along_v[0] * along_u[1] - along_v[1] * along_u[0];
    length = sqrtf(c.facing[0] * c.facing[0] + c.facing[1] * c.facing[1] + c.facing[2] * c.facing[2]);
    if (length < 1e-5f) {
        c.facing[0] = c.facing[1] = 0, c.facing[2] = c.at[2] > 1.5f ? 1 : -1;
        length = 1;
    }
    for (int k = 0; k < 3; k++) {
        c.facing[k] /= length;
    }
    return c;
}

/* A corner into the mesh, turned by `quarter` right angles about the pot's
 * axis and, when `mirrored`, seen in the mirror through the handle and spout. */
static void put(struct corner c, int quarter, int mirrored) {
    static const float cosines[4] = {1, 0, -1, 0}, sines[4] = {0, 1, 0, -1};
    float co = cosines[quarter], si = sines[quarter], flip = mirrored ? -1.0f : 1.0f;
    float y = c.at[1] * flip, ny = c.facing[1] * flip;
    vertex(c.at[0] * co - y * si, c.at[0] * si + y * co, c.at[2], c.facing[0] * co - ny * si,
           c.facing[0] * si + ny * co, c.facing[2]);
}

/* One copy of a patch, as two triangles a piece. */
static void patch_copy(const int patch[16], int quarter, int mirrored) {
    for (int i = 0; i < CUTS; i++) {
        for (int j = 0; j < CUTS; j++) {
            float u0 = (float)i / CUTS, u1 = (float)(i + 1) / CUTS, v0 = (float)j / CUTS, v1 = (float)(j + 1) / CUTS;
            struct corner a = corner_at(patch, u0, v0), b = corner_at(patch, u1, v0);
            struct corner c = corner_at(patch, u1, v1), d = corner_at(patch, u0, v1);
            put(a, quarter, mirrored), put(b, quarter, mirrored), put(c, quarter, mirrored);
            put(a, quarter, mirrored), put(c, quarter, mirrored), put(d, quarter, mirrored);
        }
    }
}

static struct mesh teapot(void) {
    struct mesh m;
    scratch_n = 0;
    for (int p = 0; p < GLUT_TEAPOT_N_INPUT_PATCHES; p++) {
        for (int copy = 0; copy < (p < WHOLE_PATCHES ? 4 : 2); copy++) {
            patch_copy(patchdata_teapot[p], p < WHOLE_PATCHES ? copy : 0, p < WHOLE_PATCHES ? 0 : copy);
        }
    }
    glscene_upload(&m);
    return m;
}

struct scene {
    struct glscene lit;
    struct mesh pot;
};

static void draw(void *scene, float angle) {
    static const float copper[3] = {0.85f, 0.45f, 0.2f};
    const struct scene *s = scene;
    float m[16];
    identity(m);
    translate(m, 0, 0, -26);
    rotate(m, 25, 0);
    rotate(m, angle, 1);
    rotate(m, -90, 0);
    translate(m, 0, 0, -1.5f);
    glscene_clear();
    glscene_draw(&s->lit, &s->pot, m, copper);
}

int main(int argc, char **argv) {
    struct glbench b;
    struct scene s;
    struct glscene_options o = glscene_options(argc, argv);
    if (glscene_begin(&s.lit, &b, &o, "teapot") != 0) {
        return 1;
    }
    s.pot = teapot();
    return glscene_run(&b, &o, "teapot", draw, &s);
}
