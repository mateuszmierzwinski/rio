/* The player's own outline in the field's lower left corner, as the kit
 * sees it (a mirror: the player's left is at the left), and under it four
 * signs that light up with what the game reads: left, jump, crouch, right.
 * So the player sees what the game sees: over the outline a dart stands on
 * every square that moved in the last second, pointing where it went.
 *
 * While the kit does not steer yet the outline is shown whole, in an amber
 * frame: the player is finding where to stand. Once it steers the frame
 * turns green and the panel shrinks, so that it hides little of the climb. */
#include "effects.h"
#include "motion.h"
#include "painting.h"

#define PAD 4
#define VECTOR_LONG 1.0f
#define VECTOR_MOST 12 /* samples: a longer movement is drawn this long, so a dart stays near its square */
#define VECTOR_WIDE 1.5f
#define VECTOR_LEAST 2 /* samples a square moved in the last second before its dart is drawn */
#define EDGE 8 /* the panel stands this far from the field's left and lower edges */

enum sign { SIGN_LEFT, SIGN_JUMP, SIGN_CROUCH, SIGN_RIGHT };

/* The panel's sizes: the outline's picture, the row of signs under it, and a sign from its middle to its points. */
struct layout {
    int32_t wide, tall;
    int32_t signs_tall, sign;
};

static const struct layout whole = {MOTION_W, MOTION_H, 30, 9}, small = {MOTION_W * 3 / 5, MOTION_H * 3 / 5, 22, 6};

struct canvas_rect painting_panel_place(bool steering) {
    const struct layout *l = steering ? &small : &whole;
    int32_t tall = l->tall + l->signs_tall + 2 * PAD;
    return (struct canvas_rect){EDGE, PAINTING_H - EDGE - tall, l->wide + 2 * PAD, tall};
}

/* The outline as a picture of its own: a sample of the player lit, the rest clear. */
static const struct canvas *outline_picture(const uint8_t *outline) {
    static uint32_t pixels[MOTION_PIXELS];
    static const struct canvas picture = {pixels, MOTION_W, MOTION_H, MOTION_W};
    const canvas_color lit = canvas_rgba(150, 255, 214, 255);
    for (int32_t i = 0; i < MOTION_PIXELS; i++) {
        pixels[i] = motion_outline_at(outline, i % MOTION_W, i / MOTION_W) ? lit : 0u;
    }
    return &picture;
}

/* A sign: a triangle that points left, up, down or right from (x, y), `reach` from its middle to its points. */
static void paint_a_sign(struct canvas *c, enum sign sign, struct canvas_rect at, bool lit) {
    static const float point[4][6] = {
        {-1, 0, 1, -1, 1, 1}, {0, -1, 1, 1, -1, 1}, {0, 1, 1, -1, -1, -1}, {1, 0, -1, -1, -1, 1},
    };
    float corners[6];
    for (int32_t i = 0; i < 6; i += 2) {
        corners[i] = (float)at.x + point[sign][i] * (float)at.w;
        corners[i + 1] = (float)at.y + point[sign][i + 1] * (float)at.w;
    }
    canvas_triangle(c, corners, lit ? canvas_rgba(255, 226, 96, 255) : canvas_rgba(255, 255, 255, 56));
}

/* The four signs in a row across `row` (its x and w the plate's, its y the signs' middle, its h a sign's reach). */
static void paint_the_signs(struct canvas *c, const struct steer_reading *reading, struct canvas_rect row) {
    const bool lit[4] = {reading->left, reading->jump, reading->crouch, reading->right};
    for (int32_t sign = 0; sign < 4; sign++) {
        struct canvas_rect at = {row.x + row.w * (2 * sign + 1) / 8, row.y, row.h, row.h};
        paint_a_sign(c, (enum sign)sign, at, lit[sign]);
    }
}

static int32_t within(int32_t samples) {
    return samples > VECTOR_MOST ? VECTOR_MOST : (samples < -VECTOR_MOST ? -VECTOR_MOST : samples);
}

/* A square's movement as a dart from the square's middle, its point where the movement went. */
static void paint_a_vector(struct canvas *c, struct canvas_rect shown, int32_t cell, struct motion_vector v) {
    float scale = (float)shown.w / (float)MOTION_W;
    float x = (float)shown.x + ((float)(cell % MOTION_CELLS_ACROSS) + 0.5f) * MOTION_CELL * scale;
    float y = (float)shown.y + ((float)(cell / MOTION_CELLS_ACROSS) + 0.5f) * MOTION_CELL * scale;
    float dx = (float)within(v.dx) * VECTOR_LONG * scale, dy = (float)within(v.dy) * VECTOR_LONG * scale;
    float across = dy > 0 ? dy : -dy, down = dx > 0 ? dx : -dx, all = across + down;
    const float corners[6] = {x + dx, y + dy, x - dy / all * VECTOR_WIDE, y + dx / all * VECTOR_WIDE,
                              x + dy / all * VECTOR_WIDE, y - dx / all * VECTOR_WIDE};
    canvas_triangle(c, corners, canvas_rgba(255, 196, 64, 255));
}

/* The vectors of the last second over the outline: where the player's squares moved. */
static void paint_the_vectors(struct canvas *c, struct canvas_rect shown, const struct motion_vector *vectors) {
    for (int32_t cell = 0; vectors != NULL && cell < MOTION_CELLS; cell++) {
        int32_t dx = vectors[cell].dx, dy = vectors[cell].dy;
        if ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) >= VECTOR_LEAST) {
            paint_a_vector(c, shown, cell, vectors[cell]);
        }
    }
}

void painting_panel(struct canvas *field, const struct painting_panel *panel) {
    const struct layout *l = panel->steering ? &small : &whole;
    struct canvas_rect plate = painting_panel_place(panel->steering);
    struct canvas_rect frame = {plate.x - 2, plate.y - 2, plate.w + 4, plate.h + 4};
    struct canvas_rect shown = {plate.x + PAD, plate.y + PAD, l->wide, l->tall};
    if (panel->outline == NULL) {
        return;
    }
    canvas_round_rect(field, frame, 10, panel->steering ? canvas_rgba(70, 214, 140, 230) : canvas_rgba(250, 190, 70, 230));
    canvas_round_rect(field, plate, 8, canvas_rgba(14, 20, 36, 236));
    canvas_scale_over(field, shown, outline_picture(panel->outline), (struct canvas_rect){0, 0, MOTION_W, MOTION_H});
    paint_the_vectors(field, shown, panel->vectors);
    paint_the_signs(field, &panel->reading, (struct canvas_rect){plate.x, shown.y + l->tall + l->signs_tall / 2, plate.w, l->sign});
}
