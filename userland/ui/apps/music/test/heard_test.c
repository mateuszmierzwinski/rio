/* heard: the window that ends where the sound server plays, across the ring's seam. */
#include "heard.h"

#include "check.h"

static struct heard h;

/* `n` frames numbered on from `first`: the left is the number, the right its negative. */
static void put(uint32_t first, uint32_t n) {
    static int16_t frames[2u * 20000u];
    for (uint32_t i = 0; i < n; i++) {
        frames[2u * i] = (int16_t)((first + i) % 30000u), frames[2u * i + 1u] = (int16_t)-(int16_t)((first + i) % 30000u);
    }
    heard_put(&h, frames, n);
}

static void test_the_window_ends_at_what_is_heard(void) {
    int16_t out[8];
    heard_reset(&h);
    CHECK(!heard_window(&h, 0, out, 4)); /* nothing yet */
    put(0, 100);
    CHECK(heard_window(&h, 0, out, 4) && out[0] == 96 && out[1] == -96 && out[6] == 99);
    CHECK(heard_window(&h, 10, out, 4) && out[0] == 86 && out[6] == 89);
    CHECK(heard_window(&h, 96, out, 4) && out[0] == 0);
    CHECK(!heard_window(&h, 97, out, 4)); /* before the first frame */
    CHECK(heard_window(&h, 0, out, 0));
}

static void test_across_the_seam(void) {
    int16_t out[8];
    heard_reset(&h);
    put(0, 16000);
    put(16000, 1000); /* 17000 put: the ring has turned once */
    CHECK(heard_window(&h, 0, out, 4) && out[0] == 16996 && out[6] == 16999);
    CHECK(heard_window(&h, 614, out, 4) && out[0] == 16382 && out[2] == 16383 && out[4] == 16384 && out[5] == -16384);
    CHECK(heard_window(&h, HEARD_FRAMES - 4u, out, 4) && out[0] == 17000 - (int)HEARD_FRAMES);
    CHECK(!heard_window(&h, HEARD_FRAMES - 3u, out, 4)); /* further back than is kept */
    put(17000, 20000);                                   /* more than the ring at once: the last are kept */
    CHECK(heard_window(&h, 0, out, 4) && out[6] == (int16_t)(36999 % 30000));
    CHECK(h.written == 37000);
    heard_put(&h, out, 0);
    CHECK(h.written == 37000);
}

int main(void) {
    test_the_window_ends_at_what_is_heard();
    test_across_the_seam();
    return failures != 0;
}
