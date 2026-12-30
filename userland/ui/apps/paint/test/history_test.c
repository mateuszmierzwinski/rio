/* history: steps back and forward, what a new change forgets, the oldest let
 * go when there is no more room, and the calls that are refused. */
#include "history.h"

#include <stdlib.h>

#include "check.h"

#define GAP 2 /* pixels past a row's end that are not the picture's */

static struct canvas picture(int32_t width, int32_t height) {
    return (struct canvas){calloc((size_t)(width + GAP) * (size_t)height, sizeof(uint32_t)), width, height, width + GAP};
}

/* Every pixel of the picture made `value`; the gaps past the rows are left 0. */
static void paint(struct canvas *c, uint32_t value) {
    for (int32_t y = 0; y < c->height; y++) {
        for (int32_t x = 0; x < c->width; x++) {
            c->px[y * c->stride + x] = value;
        }
    }
}

static bool is_all(const struct canvas *c, uint32_t value) {
    for (int32_t i = 0; i < c->stride * c->height; i++) {
        if (c->px[i] != (i % c->stride < c->width ? value : 0u)) {
            return false;
        }
    }
    return true;
}

static void change(struct history *h, struct canvas *c, uint32_t value) {
    paint(c, value);
    CHECK(history_commit(h, c));
}

static void test_room(void) {
    CHECK(history_room(640, 480) == HISTORY_STATES); /* small pictures: the count is the bound */
    CHECK(history_room(1, 1) == HISTORY_STATES);
    CHECK(history_room(1024, 768) == 21u);           /* large ones: the bytes are */
    CHECK(history_room(1024, 768) * 1024u * 768u * 4u <= HISTORY_BYTES);
    CHECK(history_room(8192, 8192) == 2u);           /* one step back at the least */
    CHECK(history_room(0, 10) == 2u && history_room(-4, -4) == 2u);
}

static void test_back_and_forward(void) {
    struct history h = {0};
    struct canvas c = picture(5, 3);
    paint(&c, 1);
    CHECK(history_begin(&h, &c) && !history_can_undo(&h) && !history_can_redo(&h));
    CHECK(!history_undo(&h, &c) && !history_redo(&h, &c) && is_all(&c, 1)); /* nothing before the first, nothing after */
    change(&h, &c, 2);
    change(&h, &c, 3);
    CHECK(history_can_undo(&h) && !history_can_redo(&h));
    CHECK(history_undo(&h, &c) && is_all(&c, 2) && history_can_redo(&h));
    CHECK(history_undo(&h, &c) && is_all(&c, 1) && !history_can_undo(&h) && !history_undo(&h, &c) && is_all(&c, 1));
    CHECK(history_redo(&h, &c) && is_all(&c, 2) && history_redo(&h, &c) && is_all(&c, 3) && !history_redo(&h, &c));
    history_end(&h);
    free(c.px);
}

static void test_a_change_forgets_what_was_undone(void) {
    struct history h = {0};
    struct canvas c = picture(4, 4);
    paint(&c, 1);
    CHECK(history_begin(&h, &c));
    change(&h, &c, 2);
    change(&h, &c, 3);
    CHECK(history_undo(&h, &c) && history_undo(&h, &c) && is_all(&c, 1));
    change(&h, &c, 9);
    CHECK(!history_can_redo(&h) && !history_redo(&h, &c) && is_all(&c, 9));
    CHECK(history_undo(&h, &c) && is_all(&c, 1) && !history_can_undo(&h));
    CHECK(history_redo(&h, &c) && is_all(&c, 9));
    history_end(&h);
    free(c.px);
}

/* What is drawn since the last commit is taken away again: how a shape being dragged out is shown. */
static void test_restore(void) {
    struct history h = {0};
    struct canvas c = picture(4, 4);
    paint(&c, 1);
    CHECK(history_begin(&h, &c));
    change(&h, &c, 2);
    paint(&c, 77);
    CHECK(history_restore(&h, &c) && is_all(&c, 2));
    CHECK(history_undo(&h, &c) && is_all(&c, 1));
    paint(&c, 78);
    CHECK(history_restore(&h, &c) && is_all(&c, 1) && history_can_redo(&h)); /* putting back forgets nothing */
    history_end(&h);
    free(c.px);
}

/* More changes than there is room for: the newest HISTORY_STATES are kept, so 32 steps go back and no more. */
static void test_the_oldest_is_let_go(void) {
    struct history h = {0};
    struct canvas c = picture(3, 2);
    uint32_t steps = 0;
    paint(&c, 100);
    CHECK(history_begin(&h, &c));
    for (uint32_t i = 1; i <= 50; i++) {
        change(&h, &c, 100 + i);
    }
    CHECK(h.count == HISTORY_STATES);
    while (history_undo(&h, &c)) {
        steps++;
    }
    CHECK(steps == HISTORY_STATES - 1u && is_all(&c, 150 - (HISTORY_STATES - 1u)));
    while (history_redo(&h, &c)) {
        steps--;
    }
    CHECK(steps == 0 && is_all(&c, 150));
    history_end(&h);
    free(c.px);
}

/* A picture so large that two states are all it may keep still has its one step back. */
static void test_a_large_picture_keeps_one_step(void) {
    struct history h = {0};
    struct canvas c = picture(4096, 2100); /* 34 MiB a state */
    paint(&c, 1);
    CHECK(history_begin(&h, &c) && h.room == 2u);
    change(&h, &c, 2);
    change(&h, &c, 3);
    CHECK(h.count == 2u && history_undo(&h, &c) && c.px[0] == 2u && !history_undo(&h, &c));
    CHECK(history_redo(&h, &c) && c.px[5] == 3u);
    history_end(&h);
    free(c.px);
}

static void test_what_is_refused(void) {
    struct history h = {0};
    struct canvas c = picture(4, 4), other = picture(5, 4), none = {NULL, 4, 4, 4}, flat = picture(4, 1);
    paint(&c, 1);
    CHECK(!history_commit(&h, &c) && !history_undo(&h, &c) && !history_redo(&h, &c) && !history_restore(&h, &c)); /* not begun */
    CHECK(!history_can_undo(&h) && !history_can_redo(&h));
    CHECK(!history_begin(&h, &none) && h.count == 0); /* no pixels */
    flat.height = 0;
    CHECK(!history_begin(&h, &flat) && h.count == 0); /* no size */
    CHECK(history_begin(&h, &c));
    change(&h, &c, 2);
    CHECK(!history_commit(&h, &other) && !history_restore(&h, &other) && !history_undo(&h, &other)); /* another size */
    CHECK(!history_commit(&h, &none) && h.count == 2u && is_all(&other, 0));
    CHECK(history_undo(&h, &c) && is_all(&c, 1)); /* and nothing was lost by asking */
    CHECK(history_begin(&h, &other) && h.count == 1u && !history_can_undo(&h)); /* begun again: the old states are gone */
    history_end(&h);
    history_end(&h); /* twice is once */
    CHECK(h.count == 0 && !history_restore(&h, &c));
    free(c.px), free(other.px), free(flat.px);
}

int main(void) {
    RUN(test_room);
    RUN(test_back_and_forward);
    RUN(test_a_change_forgets_what_was_undone);
    RUN(test_restore);
    RUN(test_the_oldest_is_let_go);
    RUN(test_a_large_picture_keeps_one_step);
    RUN(test_what_is_refused);
    return check_failures != 0;
}
