#include "listen.h"

/* The line's level at `at_ns` within the frame: it starts low (the start
 * bit) and turns at each change recorded after the first. */
static bool level_at(const struct uart_listener *u, uint64_t at_ns) {
    bool level = false;
    for (uint32_t i = 1; i < u->edges && u->edge_ns[i] <= at_ns; i++) {
        level = !level;
    }
    return level;
}

/* The frame that began at frame_ns, read at the middle of each bit. False
 * (and counted) when its stop bit is not high. */
static bool read_frame(struct uart_listener *u, uint8_t *byte) {
    uint8_t value = 0;
    for (uint32_t bit = 0; bit < 8u; bit++) {
        uint64_t middle = u->frame_ns + u->bit_ns * (2u * bit + 3u) / 2u;
        value |= level_at(u, middle) ? (uint8_t)(1u << bit) : 0u;
    }
    if (!level_at(u, u->frame_ns + u->bit_ns * 19u / 2u)) {
        u->framing_errors++;
        return false;
    }
    *byte = value;
    return true;
}

static void note_the_change(struct uart_listener *u, uint64_t now_ns, bool level) {
    if (!u->in_frame && !level) {
        u->in_frame = true;
        u->frame_ns = now_ns;
        u->edges = 0;
    }
    if (u->in_frame && u->edges < UART_EDGES) {
        u->edge_ns[u->edges++] = now_ns;
    }
}

bool uart_listen(struct uart_listener *u, uint64_t now_ns, bool level, uint8_t *byte) {
    bool got = false;
    if (!u->started) {
        u->started = true;
        u->level = level;
        return false;
    }
    /* A frame is over ten bits after its start: read it before this sample,
     * which may be the next frame's start, is taken in. */
    if (u->in_frame && now_ns >= u->frame_ns + u->bit_ns * 10u) {
        got = read_frame(u, byte);
        u->in_frame = false;
    }
    if (level != u->level) {
        u->level = level;
        note_the_change(u, now_ns, level);
    }
    return got;
}

bool spi_listen(struct spi_listener *s, bool clock, bool data, bool selected, uint8_t *byte) {
    bool rose = s->started && clock && !s->clock;
    s->started = true;
    s->clock = clock;
    if (!selected) {
        s->bits = 0; /* a byte cut short by the select going away is dropped */
        return false;
    }
    if (!rose) {
        return false;
    }
    s->shift = (uint8_t)((s->shift << 1) | (data ? 1u : 0u));
    if (++s->bits < 8u) {
        return false;
    }
    s->bits = 0;
    *byte = s->shift;
    return true;
}
