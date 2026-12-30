/* confetti: a burst flies for its steps and no longer, the same for the same seed. */
#include "confetti.h"

#include <string.h>

#include "check.h"

static void test_a_burst_rises_then_falls_and_ends(void) {
    struct confetti c;
    uint32_t steps = 0;
    int32_t highest;
    memset(&c, 0, sizeof c);
    confetti_burst(&c, 500, 300, 1);
    CHECK(confetti_flies(&c) && c.piece[0].x == 500 * 16 && c.piece[0].y == 300 * 16 && c.piece[0].vy < 0);
    (void)confetti_step(&c);
    highest = c.piece[0].y;
    CHECK(highest < 300 * 16);
    steps = 1;
    while (confetti_step(&c)) {
        steps++;
    }
    CHECK(steps + 1u == CONFETTI_STEPS && !confetti_flies(&c) && c.piece[0].y > highest);
    for (uint32_t i = 0; i < CONFETTI_PIECES; i++) {
        CHECK(c.piece[i].colour < CONFETTI_COLOURS && c.piece[i].size >= 5 && c.piece[i].size <= 9);
    }
}

static void test_nothing_flies_without_a_burst(void) {
    struct confetti c, other;
    memset(&c, 0, sizeof c);
    memset(&other, 0, sizeof other);
    CHECK(!confetti_flies(&c) && !confetti_step(&c) && c.piece[0].y == 0);
    confetti_burst(&c, 10, 10, 5);
    confetti_burst(&other, 10, 10, 5);
    CHECK(memcmp(&c, &other, sizeof c) == 0);
}

int main(void) {
    RUN(test_a_burst_rises_then_falls_and_ends);
    RUN(test_nothing_flies_without_a_burst);
    return check_failures != 0;
}
