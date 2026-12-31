/* gpio — the header's pads from a shell (plan K11.7):
 *
 *   gpio                 the header as a table: position, pad, state, level
 *   gpio read 60         a pad's level, 0 or 1
 *   gpio high 44 [ms]    the pad driven high (held `ms` milliseconds, 1000 without)
 *   gpio low 44 [ms]     and low
 *   gpio loop 63 60      drives the first pad low, high, low and reads the second each time:
 *                        "ok" when it followed (a wire between the two positions)
 *   gpio rate            how many times a second this program can read the header's levels
 *   gpio listen uart PAD BAUD [seconds]
 *                        a serial line on a pad (8 bits, no parity, 1 stop): the bytes as they come
 *   gpio listen spi CLOCK DATA SELECT [seconds]
 *                        a clocked line on three pads (mode 0, select low; SELECT 255: none)
 *   gpio spi COUNT [hz]  the real SPI bus on positions 19, 21, 23, 24: COUNT bytes clocked
 *                        (zeros sent), and what came in on position 21
 *
 * A listener reads the pads' levels as fast as this program can ask for
 * them (`gpio rate` says how fast): a serial line needs about four reads a
 * bit, a clocked line two a clock half. It ends after `seconds` (10 without)
 * or when it is told to (SIGTERM, SIGINT).
 *
 * A pad is driven only while this program runs: when it ends the pad is an
 * input again. Exit 0, 1 for something refused, 2 for a command not known. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "listen.h"
#include "riogpio.h"

#define LISTEN_SECONDS 10u
#define LINE_BYTES 16u
#define SPI_DEVICE "/dev/spidev0.0"
#define SPI_COUNT_MAX 256u
#define SPI_IOC_WR_MAX_SPEED_HZ 0x40046b04u
#define SPI_IOC_MESSAGE_1 0x40206b00u

/* Linux's `struct spi_ioc_transfer`, which /dev/spidev0.0 takes. */
struct spi_transfer {
    uint64_t tx_buf, rx_buf;
    uint32_t len, speed_hz;
    uint16_t delay_usecs;
    uint8_t bits_per_word, cs_change, tx_nbits, rx_nbits, word_delay_usecs, pad;
};

static volatile sig_atomic_t told_to_end;

static void on_signal(int number) {
    (void)number;
    told_to_end = 1;
}

static uint64_t now_ns(void) {
    struct timespec t;
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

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

/* The bytes heard so far as a line: hex, then the same as text. */
static void print_line(const uint8_t *bytes, uint32_t n) {
    char text[LINE_BYTES + 1];
    for (uint32_t i = 0; i < n; i++) {
        printf("%02x ", bytes[i]);
        text[i] = bytes[i] >= 0x20 && bytes[i] < 0x7f ? (char)bytes[i] : '.';
    }
    text[n] = '\0';
    printf("%*s|%s|\n", (int)((LINE_BYTES - n) * 3u), "", text);
    fflush(stdout);
}

/* A byte heard, kept until a line is full or the line went quiet. */
struct heard {
    uint8_t bytes[LINE_BYTES];
    uint32_t n;
    uint64_t last_ns, total;
};

static void keep(struct heard *h, uint8_t byte, uint64_t at_ns) {
    h->bytes[h->n++] = byte;
    h->last_ns = at_ns;
    h->total++;
    if (h->n == LINE_BYTES) {
        print_line(h->bytes, h->n);
        h->n = 0;
    }
}

/* What was heard and not printed, when nothing came for a fifth of a second. */
static void flush_when_quiet(struct heard *h, uint64_t at_ns) {
    if (h->n != 0 && at_ns - h->last_ns > 200000000ull) {
        print_line(h->bytes, h->n);
        h->n = 0;
    }
}

/* A pad to listen on made an input; one another program drives is listened
 * to as it is (its level is read all the same). */
static int listen_on(int g, uint32_t pad) {
    int rc = gpio_input(g, pad);
    return rc == -EBUSY ? 0 : rc;
}

static int rate(int g) {
    uint64_t all = 0, start = now_ns(), reads = 0;
    int rc = 0;
    while (rc == 0 && now_ns() - start < 500000000ull) {
        rc = gpio_levels(g, &all);
        reads++;
    }
    if (rc != 0) {
        return fail("levels", rc);
    }
    printf("%llu reads a second\n", (unsigned long long)(reads * 2u));
    return 0;
}

static int listen_uart(int g, uint32_t pad, uint32_t baud, uint32_t seconds) {
    struct uart_listener u = {.bit_ns = baud != 0 ? 1000000000ull / baud : 0};
    struct heard h = {0};
    uint64_t all = 0, start = now_ns(), now = start;
    uint8_t byte;
    int rc = u.bit_ns != 0 ? listen_on(g, pad) : -EINVAL;
    while (rc == 0 && !told_to_end && now - start < (uint64_t)seconds * 1000000000ull) {
        rc = gpio_levels(g, &all);
        now = now_ns();
        if (uart_listen(&u, now, (all >> pad) & 1u, &byte)) {
            keep(&h, byte, now);
        }
        flush_when_quiet(&h, now);
    }
    flush_when_quiet(&h, now + 1000000000ull);
    printf("%llu bytes, %llu frames with no stop bit\n", (unsigned long long)h.total, (unsigned long long)u.framing_errors);
    return rc == 0 ? 0 : fail("listen", rc);
}

/* The pads of a clocked line; `select` 255: there is none. */
struct spi_pads {
    uint32_t clock, data, select;
};

static int listen_spi(int g, const struct spi_pads *p, uint32_t seconds) {
    struct spi_listener s = {0};
    struct heard h = {0};
    uint64_t all = 0, start = now_ns(), now = start;
    uint8_t byte;
    int rc = listen_on(g, p->clock);
    rc = rc != 0 ? rc : listen_on(g, p->data);
    rc = rc != 0 || p->select == GPIO_NO_PAD ? rc : listen_on(g, p->select);
    while (rc == 0 && !told_to_end && now - start < (uint64_t)seconds * 1000000000ull) {
        rc = gpio_levels(g, &all);
        now = now_ns();
        if (spi_listen(&s, (all >> p->clock) & 1u, (all >> p->data) & 1u,
                       p->select == GPIO_NO_PAD || ((all >> p->select) & 1u) == 0, &byte)) {
            keep(&h, byte, now);
        }
        flush_when_quiet(&h, now);
    }
    flush_when_quiet(&h, now + 1000000000ull);
    printf("%llu bytes\n", (unsigned long long)h.total);
    return rc == 0 ? 0 : fail("listen", rc);
}

/* COUNT bytes clocked on the real bus, zeros out, and what came in printed. */
static int real_spi(int g, uint32_t count, uint32_t hz) {
    static uint8_t out[SPI_COUNT_MAX], in[SPI_COUNT_MAX];
    struct spi_transfer t = {.tx_buf = (uintptr_t)out, .rx_buf = (uintptr_t)in, .len = count, .speed_hz = hz, .bits_per_word = 8};
    int rc = count != 0 && count <= SPI_COUNT_MAX ? gpio_give_spi0(g) : -EINVAL, bus;
    if (rc != 0) {
        return fail("spi", rc);
    }
    bus = open(SPI_DEVICE, O_RDWR | O_CLOEXEC);
    if (bus < 0 || ioctl(bus, SPI_IOC_WR_MAX_SPEED_HZ, &hz) != 0 || ioctl(bus, SPI_IOC_MESSAGE_1, &t) < 0) {
        rc = -errno;
    }
    if (bus >= 0) {
        close(bus);
    }
    for (uint32_t at = 0; rc == 0 && at < count; at += LINE_BYTES) {
        print_line(in + at, count - at < LINE_BYTES ? count - at : LINE_BYTES);
    }
    return rc == 0 ? 0 : fail(SPI_DEVICE, rc);
}

static uint32_t number(char **argv, int argc, int at, uint32_t without) {
    return argc > at ? (uint32_t)strtoul(argv[at], NULL, 10) : without;
}

/* The commands that take more than a pad; -1 when argv names none of them. */
static int run_a_listener(int g, int argc, char **argv) {
    if (strcmp(argv[1], "rate") == 0) {
        return rate(g);
    }
    if (strcmp(argv[1], "spi") == 0 && argc >= 3) {
        return real_spi(g, number(argv, argc, 2, 0), number(argv, argc, 3, 100000));
    }
    if (strcmp(argv[1], "listen") == 0 && argc >= 5 && strcmp(argv[2], "uart") == 0) {
        return listen_uart(g, number(argv, argc, 3, 0) % 64u, number(argv, argc, 4, 0), number(argv, argc, 5, LISTEN_SECONDS));
    }
    if (strcmp(argv[1], "listen") == 0 && argc >= 6 && strcmp(argv[2], "spi") == 0) {
        struct spi_pads p = {number(argv, argc, 3, 0) % 64u, number(argv, argc, 4, 0) % 64u, number(argv, argc, 5, GPIO_NO_PAD)};
        p.select = p.select < 64u ? p.select : GPIO_NO_PAD;
        return listen_spi(g, &p, number(argv, argc, 6, LISTEN_SECONDS));
    }
    return -1;
}

static int run(int g, int argc, char **argv) {
    uint32_t pad = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : GPIO_NO_PAD;
    int level;
    if (argc < 2) {
        return show_header(g);
    }
    level = run_a_listener(g, argc, argv);
    if (level >= 0) {
        return level;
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
    fprintf(stderr, "usage: gpio | gpio read PAD | gpio high|low PAD [ms] | gpio loop OUT IN | gpio rate |\n"
                    "       gpio listen uart PAD BAUD [s] | gpio listen spi CLOCK DATA SELECT [s] | gpio spi COUNT [hz]\n");
    return 2;
}

int main(int argc, char **argv) {
    int g = gpio_open(), rc;
    if (g < 0) {
        return fail(GPIO_DEVICE, g);
    }
    (void)signal(SIGTERM, on_signal);
    (void)signal(SIGINT, on_signal);
    rc = run(g, argc, argv);
    gpio_close(g);
    return rc;
}
