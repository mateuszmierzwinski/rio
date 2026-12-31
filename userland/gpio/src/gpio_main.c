/* gpio — the header's pads from a shell (plan K11.7):
 *
 *   gpio                 the header as a table: position, pad, state, level
 *   gpio read 60         a pad's level, 0 or 1
 *   gpio high 44 [ms]    the pad driven high (held `ms` milliseconds, 1000 without)
 *   gpio low 44 [ms]     and low
 *   gpio loop 63 60      drives the first pad low, high, low and reads the second each time:
 *                        "ok" when it followed (a wire between the two positions)
 *
 * A pad is driven only while this program runs: when it ends the pad is an
 * input again. Exit 0, 1 for something refused, 2 for a command not known. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "riogpio.h"

static int fail(const char *what, int rc) {
    fprintf(stderr, "gpio: %s: %s\n", what, strerror(-rc));
    return 1;
}

static int show_header(int g) {
    static const char *const state[] = {"-", "in", "out"};
    struct gpio_header h;
    char name[12];
    int rc = gpio_read_header(g, &h);
    if (rc != 0) {
        return fail("header", rc);
    }
    for (uint32_t i = 0; i < GPIO_POSITIONS; i++) {
        const struct gpio_position *p = &h.position[i];
        gpio_position_name(p, name, sizeof name);
        if (p->pad == GPIO_NO_PAD) {
            printf("%2u  %-7s\n", i + 1u, name);
        } else {
            printf("%2u  %-7s %-3s %u  %s%s\n", i + 1u, name, state[p->state % 3u], p->level, p->role,
                   p->kind == GPIO_KIND_CONSOLE ? " (console: not given)" : "");
        }
    }
    return 0;
}

static int hold(int g, uint32_t pad, bool high, const char *ms) {
    int rc = gpio_output(g, pad, high);
    if (rc != 0) {
        return fail("output", rc);
    }
    usleep((ms != NULL ? (useconds_t)atoi(ms) : 1000u) * 1000u);
    return 0;
}

static int loop_test(int g, uint32_t out, uint32_t in) {
    static const bool levels[] = {false, true, false, true};
    int rc = gpio_input(g, in);
    for (uint32_t i = 0; rc == 0 && i < sizeof levels; i++) {
        rc = gpio_output(g, out, levels[i]);
        usleep(2000);
        if (rc == 0 && gpio_read(g, in) != (int)levels[i]) {
            printf("GPIO%u did not follow GPIO%u (%s)\n", in, out, levels[i] ? "high" : "low");
            return 1;
        }
    }
    if (rc != 0) {
        return fail("loop", rc);
    }
    printf("ok\n");
    return 0;
}

static int run(int g, int argc, char **argv) {
    uint32_t pad = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : GPIO_NO_PAD;
    int level;
    if (argc < 2) {
        return show_header(g);
    }
    if (strcmp(argv[1], "read") == 0 && argc == 3) {
        level = gpio_read(g, pad);
        if (level < 0) {
            return fail("read", level);
        }
        printf("%d\n", level);
        return 0;
    }
    if ((strcmp(argv[1], "high") == 0 || strcmp(argv[1], "low") == 0) && argc >= 3) {
        return hold(g, pad, argv[1][0] == 'h', argc > 3 ? argv[3] : NULL);
    }
    if (strcmp(argv[1], "loop") == 0 && argc == 4) {
        return loop_test(g, pad, (uint32_t)strtoul(argv[3], NULL, 10));
    }
    fprintf(stderr, "usage: gpio | gpio read PAD | gpio high|low PAD [ms] | gpio loop OUT IN\n");
    return 2;
}

int main(int argc, char **argv) {
    int g = gpio_open(), rc;
    if (g < 0) {
        return fail(GPIO_DEVICE, g);
    }
    rc = run(g, argc, argv);
    gpio_close(g);
    return rc;
}
