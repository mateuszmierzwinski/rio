#include "core/slotbits.h"

void slotbits_fill(uint64_t *bits, uint32_t slots) {
    for (uint32_t w = 0; w < SLOTBITS_WORDS(slots); w++) {
        uint32_t left = slots - w * SLOTBITS_WORD;
        bits[w] = left >= SLOTBITS_WORD ? ~0ull : (1ull << left) - 1ull;
    }
}

uint32_t slotbits_next(const uint64_t *bits, uint32_t slots, uint32_t from) {
    uint32_t w = from / SLOTBITS_WORD;
    uint64_t word;
    if (from >= slots) {
        return slots;
    }
    word = bits[w] & (~0ull << (from % SLOTBITS_WORD));
    while (word == 0u) {
        if (++w >= SLOTBITS_WORDS(slots)) {
            return slots;
        }
        word = bits[w];
    }
    from = w * SLOTBITS_WORD + (uint32_t)__builtin_ctzll(word);
    return from < slots ? from : slots;
}

uint32_t slotbits_round_next(const uint64_t *bits, uint32_t slots, struct slotbits_round *r) {
    uint32_t i = slotbits_next(bits, slots, r->at);
    if (!r->wrapped && i >= slots) {
        r->wrapped = true;
        i = slotbits_next(bits, slots, 0);
    }
    if (r->wrapped && i >= r->cursor) {
        r->at = slots;
        return slots; /* back at the cursor, or nothing before it */
    }
    r->at = i + 1u;
    return i;
}
