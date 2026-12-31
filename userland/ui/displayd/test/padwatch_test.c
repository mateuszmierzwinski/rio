#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "padwatch.h"

static struct pads_area area = {.magic = PADS_MAGIC};
static struct {
    uint32_t count, front, n;
    struct pad pad;
} heard;

static void tell(void *ctx, uint32_t front, uint32_t n, const struct pad *p) {
    (void)ctx;
    heard.count++, heard.front = front, heard.n = n, heard.pad = *p;
}

static void test_a_pad_told_when_it_comes_moves_and_goes(void) {
    struct padwatch w = {.area = &area};
    struct pad_state s = {.buttons = PAD_A};
    assert(padwatch_look(&w, 5, tell, NULL) == 0); /* no pad: nothing to tell */
    pads_put(&area, 1, 0x045e, 0x028e, "pad");
    assert(padwatch_look(&w, 5, tell, NULL) == 1 && heard.front == 5 && heard.n == 1 && heard.pad.present);
    assert(padwatch_look(&w, 5, tell, NULL) == 0); /* nothing changed */
    pads_move(&area, 1, &s);
    assert(padwatch_look(&w, 5, tell, NULL) == 1 && heard.pad.state.buttons == PAD_A);
    pads_move(&area, 1, &s); /* written again the same: the count moved, the pad did not */
    assert(padwatch_look(&w, 5, tell, NULL) == 0);
    pads_gone(&area, 1);
    assert(padwatch_look(&w, 5, tell, NULL) == 1 && !heard.pad.present);
}

static void test_a_window_that_comes_to_the_front_is_told_the_pads(void) {
    struct padwatch w = {.area = &area};
    pads_put(&area, 0, 1, 2, "pad");
    assert(padwatch_look(&w, 5, tell, NULL) == 1);
    heard.count = 0;
    assert(padwatch_look(&w, 9, tell, NULL) == 1 && heard.front == 9 && heard.n == 0 && heard.pad.present);
    assert(padwatch_look(&w, 0, tell, NULL) == 0); /* no window in front: nobody told */
    pads_gone(&area, 0);
    assert(padwatch_look(&w, 0, tell, NULL) == 0);
    assert(padwatch_look(&w, 9, tell, NULL) == 0 && heard.count == 1); /* a pad that is gone is not news to the next window */
}

static void test_no_area_or_a_strange_one(void) {
    static struct pads_area strange;
    struct padwatch none = {0}, odd = {.area = &strange};
    assert(padwatch_look(&none, 5, tell, NULL) == 0 && padwatch_look(&odd, 5, tell, NULL) == 0);
}

int main(void) {
    test_a_pad_told_when_it_comes_moves_and_goes();
    test_a_window_that_comes_to_the_front_is_told_the_pads();
    test_no_area_or_a_strange_one();
    puts("padwatch: ok");
    return 0;
}
