/* undo: each kind of step back and forward again, a new step forgetting what
 * could be gone forward to, the two bounds on its memory, and steps that do
 * not fit the document they are given leaving it alone. */
#include "undo.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define A 0xff0000aau
#define B 0xff0000bbu
#define ROOMY ((size_t)1u << 20)

/* A 4 x 4 document of one layer filled with A, and its selection. */
static void begin(struct document *d, struct selection *s) {
    CHECK(doc_begin(d, 4, 4) && doc_add(d, "one") && select_begin(s, 4, 4));
    for (int i = 0; i < 16; i++) {
        d->layer[0].px[i] = A;
    }
}

static void end(struct undo *u, struct document *d, struct selection *s) {
    undo_end(u);
    CHECK(u->bytes == 0 && u->count == 0 && u->at == 0);
    doc_end(d), select_end(s);
}

/* The middle four pixels of the active layer given a colour, kept as a region step. True when it was kept. */
static bool paint_the_middle(struct undo *u, struct document *d, uint32_t colour) {
    struct canvas_rect middle = {1, 1, 2, 2};
    uint32_t before[16];
    memcpy(before, d->layer[d->active].px, sizeof before);
    for (int32_t y = 1; y < 3; y++) {
        d->layer[d->active].px[y * 4 + 1] = d->layer[d->active].px[y * 4 + 2] = colour;
    }
    return undo_keep_region(u, d->active, before, 4, middle, NULL);
}

static void test_a_region(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    CHECK(!undo_can_back(&u) && !undo_can_forward(&u) && !undo_back(&u, &d, &s) && !undo_forward(&u, &d, &s));
    CHECK(paint_the_middle(&u, &d, B) && u.count == 1 && u.bytes == 16 && undo_can_back(&u) && !undo_can_forward(&u));
    CHECK(undo_back(&u, &d, &s) && d.layer[0].px[5] == A && d.layer[0].px[10] == A && d.layer[0].px[0] == A);
    CHECK(!undo_can_back(&u) && undo_can_forward(&u) && !undo_back(&u, &d, &s));
    CHECK(undo_forward(&u, &d, &s) && d.layer[0].px[5] == B && d.layer[0].px[6] == B && d.layer[0].px[4] == A);
    CHECK(d.layer[0].px[9] == B && d.layer[0].px[10] == B && d.layer[0].px[11] == A && !undo_forward(&u, &d, &s));
    CHECK(undo_keep_region(&u, 0, d.layer[0].px, 4, (struct canvas_rect){0, 0, 0, 0}, NULL) && u.count == 1); /* no area: no step */
    end(&u, &d, &s);
}

static void test_a_new_step_forgets_what_was_ahead(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    CHECK(paint_the_middle(&u, &d, B) && paint_the_middle(&u, &d, 0xff0000ccu) && u.count == 2);
    CHECK(undo_back(&u, &d, &s) && d.layer[0].px[5] == B && undo_can_forward(&u));
    CHECK(paint_the_middle(&u, &d, 0xff0000ddu) && u.count == 2 && !undo_can_forward(&u) && u.bytes == 32);
    CHECK(undo_back(&u, &d, &s) && d.layer[0].px[5] == B && undo_back(&u, &d, &s) && d.layer[0].px[5] == A);
    end(&u, &d, &s);
}

static void test_the_selection(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    CHECK(undo_keep_selection(&u, &s) && u.bytes == 16);
    select_all(&s);
    CHECK(undo_back(&u, &d, &s) && !s.any && !select_holds(&s, 0, 0));
    CHECK(undo_forward(&u, &d, &s) && s.any && select_holds(&s, 3, 3));
    end(&u, &d, &s);
}

static void test_a_region_with_its_selection(void) {
    struct undo u;
    struct document d;
    struct selection s;
    uint32_t before[16];
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    CHECK(select_rect(&s, (struct draw_point){0, 0}, (struct draw_point){0, 0}, SELECT_REPLACE));
    memcpy(before, d.layer[0].px, sizeof before);
    CHECK(undo_keep_region(&u, 0, before, 4, (struct canvas_rect){0, 0, 4, 4}, &s) && u.bytes == 64 + 16);
    d.layer[0].px[0] = B;
    CHECK(select_shift(&s, 1, 0));
    CHECK(undo_back(&u, &d, &s) && d.layer[0].px[0] == A && select_holds(&s, 0, 0) && !select_holds(&s, 1, 0));
    CHECK(undo_forward(&u, &d, &s) && d.layer[0].px[0] == B && select_holds(&s, 1, 0) && !select_holds(&s, 0, 0));
    CHECK(undo_keep_region(&u, 0, before, 4, (struct canvas_rect){0, 0, 0, 0}, &s) && u.count == 2); /* no area: the selection alone */
    end(&u, &d, &s);
}

static void test_a_layers_look(void) {
    struct undo u;
    struct document d;
    struct selection s;
    const uint32_t *px;
    begin(&d, &s);
    px = d.layer[0].px;
    undo_begin(&u, ROOMY);
    CHECK(undo_keep_look(&u, 0, &d.layer[0]) && u.bytes == 0 && u.count == 1);
    d.layer[0].opacity = 30, d.layer[0].blend = BLEND_SCREEN, d.layer[0].visible = false;
    CHECK(undo_back(&u, &d, &s) && d.layer[0].opacity == LAYER_OPAQUE && d.layer[0].blend == BLEND_NORMAL && d.layer[0].visible);
    CHECK(d.layer[0].px == px && d.layer[0].px[0] == A); /* its pixels are not part of it */
    CHECK(undo_forward(&u, &d, &s) && d.layer[0].opacity == 30 && d.layer[0].blend == BLEND_SCREEN && !d.layer[0].visible);
    CHECK(d.layer[0].px == px);
    end(&u, &d, &s);
}

static void test_the_whole_document(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    select_all(&s);
    CHECK(undo_keep_document(&u, &d, &s) && u.bytes == 64 + 16);
    doc_end(&d), select_end(&s); /* the picture becomes another size with two layers and nothing selected */
    CHECK(doc_begin(&d, 2, 3) && doc_add(&d, "x") && doc_add(&d, "y") && select_begin(&s, 2, 3));
    CHECK(undo_back(&u, &d, &s) && d.width == 4 && d.height == 4 && d.count == 1 && d.layer[0].px[15] == A);
    CHECK(s.width == 4 && s.any && u.bytes == 2 * 24 + 6); /* the step now holds the other document */
    CHECK(undo_forward(&u, &d, &s) && d.width == 2 && d.height == 3 && d.count == 2 && s.width == 2 && !s.any);
    CHECK(u.bytes == 64 + 16);
    end(&u, &d, &s);
}

static void test_bounded_by_bytes(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, 40); /* room for two steps of 16 bytes, not three */
    CHECK(paint_the_middle(&u, &d, 1) && paint_the_middle(&u, &d, 2) && u.count == 2 && u.bytes == 32);
    CHECK(paint_the_middle(&u, &d, 3) && u.count == 2 && u.bytes == 32); /* the oldest was let go */
    CHECK(undo_back(&u, &d, &s) && d.layer[0].px[5] == 2 && undo_back(&u, &d, &s) && d.layer[0].px[5] == 1);
    CHECK(!undo_back(&u, &d, &s)); /* back to A is no longer there */
    CHECK(undo_forward(&u, &d, &s) && undo_forward(&u, &d, &s) && d.layer[0].px[5] == 3);
    /* A step larger than the whole limit is not kept, and nothing older either. */
    CHECK(!undo_keep_document(&u, &d, &s) && u.count == 0 && u.bytes == 0 && !undo_can_back(&u));
    CHECK(paint_the_middle(&u, &d, 4) && u.count == 1); /* and the history goes on from there */
    end(&u, &d, &s);
}

static void test_bounded_by_steps(void) {
    struct undo u;
    struct document d;
    struct selection s;
    uint32_t back = 0;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    for (uint32_t i = 1; i <= UNDO_STEPS + 5u; i++) {
        CHECK(paint_the_middle(&u, &d, i));
    }
    CHECK(u.count == UNDO_STEPS && u.bytes == UNDO_STEPS * 16u);
    while (undo_back(&u, &d, &s)) {
        back++;
    }
    CHECK(back == UNDO_STEPS && d.layer[0].px[5] == 5u); /* the first five steps were let go */
    end(&u, &d, &s);
}

static void test_a_step_that_does_not_fit_is_refused(void) {
    struct undo u;
    struct document d, small;
    struct selection s, small_s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    CHECK(doc_begin(&small, 2, 2) && doc_add(&small, "small") && select_begin(&small_s, 2, 2));
    CHECK(paint_the_middle(&u, &d, B));
    CHECK(!undo_back(&u, &small, &small_s) && small.layer[0].px[3] == 0u && undo_can_back(&u)); /* its area is outside */
    CHECK(undo_back(&u, &d, &s) && !undo_forward(&u, &small, &small_s) && undo_forward(&u, &d, &s));
    CHECK(undo_keep_selection(&u, &s) && !undo_back(&u, &d, &small_s)); /* a mask of another size */
    d.active = 0;
    CHECK(doc_add(&d, "two") && paint_the_middle(&u, &d, B) && doc_delete(&d) && d.count == 1);
    CHECK(!undo_back(&u, &d, &s)); /* the layer it was made on is gone */
    doc_end(&small), select_end(&small_s);
    end(&u, &d, &s);
}

static void test_dropping_the_newest(void) {
    struct undo u;
    struct document d;
    struct selection s;
    begin(&d, &s);
    undo_begin(&u, ROOMY);
    undo_drop_newest(&u); /* nothing to drop */
    CHECK(paint_the_middle(&u, &d, B) && undo_keep_document(&u, &d, &s) && u.count == 2);
    undo_drop_newest(&u);
    CHECK(u.count == 1 && u.at == 1 && u.bytes == 16 && undo_back(&u, &d, &s) && d.layer[0].px[5] == A);
    end(&u, &d, &s);
}

int main(void) {
    RUN(test_a_region);
    RUN(test_a_new_step_forgets_what_was_ahead);
    RUN(test_the_selection);
    RUN(test_a_region_with_its_selection);
    RUN(test_a_layers_look);
    RUN(test_the_whole_document);
    RUN(test_bounded_by_bytes);
    RUN(test_bounded_by_steps);
    RUN(test_a_step_that_does_not_fit_is_refused);
    RUN(test_dropping_the_newest);
    return check_failures != 0;
}
