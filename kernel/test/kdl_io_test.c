/* KDL's polled console (core/kdl_io.h, plan K3.1), against a fake 16550.
 *
 * The fake models the two things KDL relies on: LSR's THR-empty bit (held
 * busy for a number of polls, or for ever to play a dead UART) and DATA_READY
 * over a queue of received bytes. Nothing here touches interrupts, because
 * kdl_io must not need them. */
#include "core/kdl_io.h"
#include "ktest.h"
#include <string.h>

static struct {
    char tx[512];
    size_t tx_len;
    int busy_polls; /* THR reads busy this many more times; -1 = for ever */
    const char *rx;
    size_t rx_pos;
} fake;

static uint8_t fake_read(void *self, uint32_t reg) {
    (void)self;
    if (reg == KDL_UART_LSR) {
        uint8_t lsr = fake.rx[fake.rx_pos] != '\0' ? KDL_LSR_DATA_READY : 0u;
        if (fake.busy_polls == 0) {
            lsr |= KDL_LSR_THR_EMPTY;
        } else if (fake.busy_polls > 0) {
            fake.busy_polls--;
        }
        return lsr;
    }
    return (uint8_t)fake.rx[fake.rx_pos++]; /* RBR */
}

static void fake_write(void *self, uint32_t reg, uint8_t value) {
    (void)self;
    if (reg == KDL_UART_THR && fake.tx_len + 1 < sizeof fake.tx) {
        fake.tx[fake.tx_len++] = (char)value;
        fake.tx[fake.tx_len] = '\0';
    }
}

static void reset(int busy, const char *rx) {
    memset(&fake, 0, sizeof fake);
    fake.busy_polls = busy;
    fake.rx = rx;
    struct kdl_uart_port p = {fake_read, fake_write, NULL};
    kdl_io_init(&p);
}

static void newlines_become_crlf(void) {
    reset(0, "");
    kdl_io_puts("KDL> threads\nKDL_END rc=0\n");
    KTEST_CHECK_STR(fake.tx, "KDL> threads\r\nKDL_END rc=0\r\n");
    KTEST_CHECK(kdl_io_stats().sent == strlen(fake.tx));
}

static void a_slow_transmitter_is_waited_for(void) {
    reset(1000, "");
    KTEST_CHECK(kdl_io_putc('x'));
    KTEST_CHECK_STR(fake.tx, "x");
    KTEST_CHECK(kdl_io_stats().tx_timeouts == 0);
}

/* A UART that never empties costs a bounded wait per byte, never a hang. */
static void a_dead_transmitter_times_out_and_counts(void) {
    reset(-1, "");
    KTEST_CHECK(!kdl_io_putc('x'));
    kdl_io_puts("ab");
    KTEST_CHECK(kdl_io_stats().tx_timeouts == 3);
    KTEST_CHECK(fake.tx_len == 0);
}

static void getc_is_non_blocking(void) {
    reset(0, "q");
    KTEST_CHECK(kdl_io_getc() == 'q');
    KTEST_CHECK(kdl_io_getc() == -1);
    KTEST_CHECK(kdl_io_stats().received == 1);
}

static void readline_edits_and_echoes(void) {
    reset(0, "thr\x7f" "reads\x01 12\x08" "3\r");
    char line[32];
    KTEST_CHECK(kdl_io_readline(line, sizeof line, true, 0) == 10); /* "threads 13" */
    KTEST_CHECK_STR(line, "threads 13");
    KTEST_CHECK_STR(fake.tx, "thr\b \breads 12\b \b3\r\n");
}

static void readline_drops_what_does_not_fit(void) {
    reset(0, "abcdefgh\n");
    char line[5];
    KTEST_CHECK(kdl_io_readline(line, sizeof line, false, 0) == 4);
    KTEST_CHECK_STR(line, "abcd");
}

static void readline_wait_runs_out(void) {
    reset(0, "ab");
    char line[8];
    KTEST_CHECK(kdl_io_readline(line, sizeof line, false, 100) == -1);
    KTEST_CHECK_STR(line, "ab");
}

/* Before init (or with an empty port) nothing faults: output is dropped and
 * input reads as nothing. */
static void an_unset_port_is_harmless(void) {
    kdl_io_init(NULL);
    KTEST_CHECK(!kdl_io_putc('x'));
    kdl_io_puts("ignored\n");
    KTEST_CHECK(kdl_io_getc() == -1);
    char line[4];
    KTEST_CHECK(kdl_io_readline(line, sizeof line, false, 0) == -1);
}

int main(void) {
    KTEST_RUN(newlines_become_crlf);
    KTEST_RUN(a_slow_transmitter_is_waited_for);
    KTEST_RUN(a_dead_transmitter_times_out_and_counts);
    KTEST_RUN(getc_is_non_blocking);
    KTEST_RUN(readline_edits_and_echoes);
    KTEST_RUN(readline_drops_what_does_not_fit);
    KTEST_RUN(readline_wait_runs_out);
    KTEST_RUN(an_unset_port_is_harmless);
    return ktest_failures();
}
