/* A sketch run over pretended pads (sketch.h): init and loop, the pins'
 * words, what is refused, and a loop that never returns being stopped. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "sketch.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct {
    bool output[64], level[64];
    uint32_t writes, asked, stop_after;
    uint64_t now;
    char said[8][64];
    uint32_t lines;
} pads;

static int fake_mode(void *self, uint32_t pad, bool output) {
    (void)self;
    if (pad == 19) {
        return -EPERM;
    }
    pads.output[pad] = output;
    return 0;
}

static int fake_write(void *self, uint32_t pad, bool high) {
    (void)self;
    if (!pads.output[pad]) {
        return -EBUSY;
    }
    pads.level[pad] = high;
    pads.writes++;
    return 0;
}

static int fake_read(void *self, uint32_t pad) {
    (void)self;
    return pad == 19 ? -EPERM : (int)pads.level[pad];
}

static void fake_sleep(void *self, uint32_t ms) {
    (void)self;
    pads.now += ms;
}

static uint64_t fake_now(void *self) {
    (void)self;
    return pads.now;
}

static void fake_say(void *self, const char *line) {
    (void)self;
    if (pads.lines < 8) {
        snprintf(pads.said[pads.lines++], sizeof pads.said[0], "%s", line);
    }
}

static bool fake_stopped(void *self) {
    (void)self;
    return pads.stop_after != 0 && ++pads.asked > pads.stop_after;
}

static const struct sketch_port port = {fake_mode, fake_write, fake_read, fake_sleep, fake_now, fake_say, fake_stopped, NULL};

static enum sketch_end run(const char *source, uint32_t loops, char *fault) {
    memset(&pads, 0, sizeof pads);
    return sketch_run(source, &port, loops, fault);
}

static void test_blink(void) {
    char fault[SKETCH_FAULT];
    enum sketch_end end = run("led = 44\n"
                              "function init() pinMode(led, OUTPUT) print('ready', led) end\n"
                              "function loop() digitalWrite(led, HIGH) delay(500) digitalWrite(led, LOW) delay(500) end\n",
                              3, fault);
    CHECK(end == SKETCH_STOPPED && fault[0] == '\0' && pads.output[44] && pads.writes == 6 && !pads.level[44]);
    CHECK(pads.now == 3000 && pads.lines == 1 && strcmp(pads.said[0], "ready 44") == 0);
}

static void test_reading_and_the_clock(void) {
    char fault[SKETCH_FAULT];
    enum sketch_end end = run("function init() pinMode(60, INPUT) pinMode(63, OUTPUT) digitalWrite(63, true) end\n"
                              "function loop() print(digitalRead(63), digitalRead(60), millis()) delay(7) end\n",
                              2, fault);
    CHECK(end == SKETCH_STOPPED && pads.lines == 2 && strcmp(pads.said[0], "1 0 0") == 0);
    CHECK(strcmp(pads.said[1], "1 0 7") == 0);
}

static void test_a_program_without_loop_runs_init_alone(void) {
    char fault[SKETCH_FAULT];
    CHECK(run("function init() print('once') end", 0, fault) == SKETCH_NO_LOOP && pads.lines == 1);
    CHECK(run("print(string.rep('a', 3), math.max(2, 9), #table.pack(1, 2))", 0, fault) == SKETCH_NO_LOOP);
    CHECK(strcmp(pads.said[0], "aaa 9 2") == 0);
}

static void test_faults_say_what_and_where(void) {
    char fault[SKETCH_FAULT];
    CHECK(run("function init() pinMode(19, OUTPUT) end", 1, fault) == SKETCH_FAULTED);
    CHECK(strstr(fault, "GPIO19 is not a pin of the header") != NULL);
    CHECK(run("function loop() digitalWrite(44, HIGH) end", 1, fault) == SKETCH_FAULTED);
    CHECK(strstr(fault, "not made an OUTPUT first") != NULL);
    CHECK(run("function loop( end", 1, fault) == SKETCH_FAULTED && strstr(fault, ":1:") != NULL);
    CHECK(run("function loop() pinMode(99, OUTPUT) end", 1, fault) == SKETCH_FAULTED && strstr(fault, "0 to 63") != NULL);
    CHECK(run("function loop() nothing() end", 1, fault) == SKETCH_FAULTED && strstr(fault, "nothing") != NULL);
}

static void test_nothing_outside_the_sketch_is_reachable(void) {
    char fault[SKETCH_FAULT];
    CHECK(run("print(io, os, package, debug, require, dofile, loadfile, load)", 0, fault) == SKETCH_NO_LOOP);
    CHECK(strcmp(pads.said[0], "nil nil nil nil nil nil nil nil") == 0);
}

static void test_a_loop_that_never_returns_is_stopped(void) {
    char fault[SKETCH_FAULT];
    memset(&pads, 0, sizeof pads);
    pads.stop_after = 50;
    CHECK(sketch_run("function loop() while true do end end", &port, 0, fault) == SKETCH_STOPPED && fault[0] == '\0');
    memset(&pads, 0, sizeof pads);
    pads.stop_after = 5;
    CHECK(sketch_run("function loop() delay(100000) end", &port, 0, fault) == SKETCH_STOPPED && pads.now < 1000);
    memset(&pads, 0, sizeof pads);
    pads.stop_after = 3;
    CHECK(sketch_run("n = 0 function loop() n = n + 1 end", &port, 0, fault) == SKETCH_STOPPED);
}

static void test_pad_faults_in_words(void) {
    char why[96];
    sketch_pad_fault(5, -EPERM, why, sizeof why);
    CHECK(strstr(why, "GPIO5 is not a pin") != NULL);
    sketch_pad_fault(44, -EBUSY, why, sizeof why);
    CHECK(strstr(why, "GPIO44 is in use") != NULL);
    sketch_pad_fault(44, -EIO, why, sizeof why);
    CHECK(strncmp(why, "GPIO44: ", 8) == 0);
}

int main(void) {
    test_blink();
    test_reading_and_the_clock();
    test_a_program_without_loop_runs_init_alone();
    test_faults_say_what_and_where();
    test_nothing_outside_the_sketch_is_reachable();
    test_a_loop_that_never_returns_is_stopped();
    test_pad_faults_in_words();
    if (failures == 0) {
        printf("sketch_test: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
