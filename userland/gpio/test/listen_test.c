/* The listeners (listen.h) over made-up samples: a serial line sampled
 * several times a bit, and a clocked line. */
#include <stdio.h>
#include <string.h>

#include "listen.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

#define BIT_NS 104166u /* 9600 baud */

static uint8_t heard[16];
static uint32_t heard_n;
static uint64_t clock_ns;

/* The line held at `level` for `bits` bit times, sampled every `step_ns`. */
static void hold(struct uart_listener *u, bool level, uint32_t bits, uint64_t step_ns) {
    uint64_t until = clock_ns + (uint64_t)bits * BIT_NS;
    uint8_t byte;
    for (; clock_ns < until; clock_ns += step_ns) {
        if (uart_listen(u, clock_ns, level, &byte) && heard_n < sizeof heard) {
            heard[heard_n++] = byte;
        }
    }
    clock_ns = until;
}

static void send(struct uart_listener *u, uint8_t byte, bool good_stop, uint64_t step_ns) {
    hold(u, false, 1, step_ns);
    for (uint32_t bit = 0; bit < 8; bit++) {
        hold(u, (byte >> bit) & 1u, 1, step_ns);
    }
    hold(u, good_stop, 1, step_ns);
}

static void fresh(struct uart_listener *u) {
    memset(u, 0, sizeof *u);
    u->bit_ns = BIT_NS;
    heard_n = 0;
    clock_ns = 1000000;
}

static void test_serial_bytes_are_read(void) {
    struct uart_listener u;
    fresh(&u);
    hold(&u, true, 5, 20000);
    send(&u, 'R', true, 20000);
    send(&u, 'I', true, 20000); /* back to back: the next start follows the stop at once */
    send(&u, 0x00, true, 20000);
    send(&u, 0xff, true, 20000);
    hold(&u, true, 12, 20000);
    send(&u, 'O', true, 20000);
    hold(&u, true, 12, 20000);
    CHECK(heard_n == 5 && memcmp(heard, "RI\x00\xffO", 5) == 0 && u.framing_errors == 0);
}

static void test_a_coarser_sampling_still_reads(void) {
    struct uart_listener u;
    fresh(&u);
    hold(&u, true, 3, 31000); /* a little over three samples a bit, not in step with it */
    send(&u, 0xa5, true, 31000);
    hold(&u, true, 12, 31000);
    send(&u, 0x3c, true, 31000);
    hold(&u, true, 12, 31000);
    CHECK(heard_n == 2 && heard[0] == 0xa5 && heard[1] == 0x3c);
}

static void test_a_frame_without_its_stop_is_counted_not_read(void) {
    struct uart_listener u;
    fresh(&u);
    hold(&u, true, 3, 20000);
    send(&u, 0x41, false, 20000);
    hold(&u, true, 12, 20000);
    CHECK(u.framing_errors >= 1 && (heard_n == 0 || heard[0] != 0x41));
}

static void test_a_quiet_line_gives_nothing(void) {
    struct uart_listener u;
    fresh(&u);
    hold(&u, true, 200, 20000);
    CHECK(heard_n == 0 && u.framing_errors == 0);
}

/* One byte clocked out, most significant bit first, two samples a half-clock. */
static uint32_t clock_out(struct spi_listener *s, uint8_t byte, bool selected, uint8_t *got) {
    uint32_t n = 0;
    for (int bit = 7; bit >= 0; bit--) {
        bool data = (byte >> bit) & 1u;
        n += spi_listen(s, false, data, selected, got) ? 1u : 0u;
        n += spi_listen(s, false, data, selected, got) ? 1u : 0u;
        n += spi_listen(s, true, data, selected, got) ? 1u : 0u;
        n += spi_listen(s, true, data, selected, got) ? 1u : 0u;
    }
    return n;
}

static void test_clocked_bytes_are_read(void) {
    struct spi_listener s;
    uint8_t got = 0;
    memset(&s, 0, sizeof s);
    CHECK(clock_out(&s, 0x9f, true, &got) == 1 && got == 0x9f);
    CHECK(clock_out(&s, 0x01, true, &got) == 1 && got == 0x01);
    CHECK(clock_out(&s, 0xee, false, &got) == 0); /* not selected: not ours */
    CHECK(clock_out(&s, 0x80, true, &got) == 1 && got == 0x80);
}

static void test_a_byte_cut_short_is_dropped(void) {
    struct spi_listener s;
    uint8_t got = 0;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 3; i++) { /* three bits, then the select goes away */
        (void)spi_listen(&s, false, true, true, &got);
        (void)spi_listen(&s, true, true, true, &got);
    }
    (void)spi_listen(&s, false, true, false, &got);
    CHECK(clock_out(&s, 0x42, true, &got) == 1 && got == 0x42);
    memset(&s, 0, sizeof s);
    CHECK(!spi_listen(&s, true, true, true, &got)); /* a clock found high at the start is no edge */
}

int main(void) {
    test_serial_bytes_are_read();
    test_a_coarser_sampling_still_reads();
    test_a_frame_without_its_stop_is_counted_not_read();
    test_a_quiet_line_gives_nothing();
    test_clocked_bytes_are_read();
    test_a_byte_cut_short_is_dropped();
    if (failures == 0) {
        printf("listen_test: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
