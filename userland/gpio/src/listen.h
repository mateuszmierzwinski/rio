/* listen — bytes made of a pad's levels over time (plan E4.37): a serial
 * line (8 data bits, no parity, one stop bit, idle high) and a clocked
 * line (SPI mode 0: a bit taken on each rising clock edge, most
 * significant first, while the select pad is low). The levels are whatever
 * a listener sampled and when; these only work the bytes out, so they run
 * on a build machine with made-up samples. A listener that samples slower
 * than the line changes misses bits: for a serial line it needs several
 * samples a bit. */
#ifndef RIO_GPIO_LISTEN_H
#define RIO_GPIO_LISTEN_H

#include <stdbool.h>
#include <stdint.h>

#define UART_EDGES 16u

/* A serial line being read. Zero it but for bit_ns. */
struct uart_listener {
    uint64_t bit_ns;  /* one bit's time: 1e9 / baud */
    bool level;       /* the line as last sampled */
    bool started;     /* a level was seen */
    bool in_frame;
    uint64_t frame_ns;               /* when the start bit's edge was seen */
    uint64_t edge_ns[UART_EDGES];    /* the changes since, in order (the first is the start edge) */
    uint32_t edges;
    uint64_t framing_errors;         /* frames whose stop bit was low */
};

/* One sample: the level at `now_ns`. True when a byte was completed, into *byte. */
bool uart_listen(struct uart_listener *u, uint64_t now_ns, bool level, uint8_t *byte);

/* A clocked line being read. Zero it. */
struct spi_listener {
    bool clock, started;
    uint8_t shift;
    uint32_t bits;
};

/* One sample of the three pads (`selected`: the select pad is low, or
 * there is none). True when a byte was completed, into *byte. */
bool spi_listen(struct spi_listener *s, bool clock, bool data, bool selected, uint8_t *byte);

#endif
