#include "clipboard.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define WRITER_TRIES 1000u /* then the one in the area is taken for dead */
#define READER_TRIES 64u

struct clipboard_area *clipboard_open(void) {
    static struct clipboard_area *mapped;
    int fd = mapped == NULL ? open(CLIPBOARD_DEVICE, O_RDWR | O_CLOEXEC) : -1;
    void *p = fd >= 0 ? mmap(NULL, CLIPBOARD_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
        close(fd);
    }
    if (p != MAP_FAILED) {
        mapped = p;
    }
    return mapped;
}

/* `length` cut back so that it does not end inside a UTF-8 character. */
static uint32_t whole_characters(const char *text, uint32_t length, uint32_t full) {
    if (length >= full) {
        return full;
    }
    while (length > 0 && ((unsigned char)text[length] & 0xc0u) == 0x80u) {
        length--;
    }
    return length;
}

/* Enters the area: `changes` made odd, and what it then is. */
static uint32_t enter(struct clipboard_area *a) {
    uint32_t seen = atomic_load_explicit(&a->changes, memory_order_acquire);
    for (uint32_t i = 0; i < WRITER_TRIES; i++) {
        if ((seen & 1u) == 0 &&
            atomic_compare_exchange_weak_explicit(&a->changes, &seen, seen + 1u, memory_order_acq_rel,
                                                  memory_order_acquire)) {
            return seen + 1u;
        }
        seen = atomic_load_explicit(&a->changes, memory_order_acquire);
    }
    seen |= 1u; /* a writer that never left: its place is taken */
    atomic_store_explicit(&a->changes, seen, memory_order_release);
    return seen;
}

void clipboard_put(struct clipboard_area *a, const char *text, uint32_t length) {
    uint32_t kept = whole_characters(text, length < CLIPBOARD_TEXT_MAX ? length : CLIPBOARD_TEXT_MAX, length);
    uint32_t odd = enter(a);
    memcpy(a->text, text, kept);
    a->length = kept;
    atomic_store_explicit(&a->changes, odd + 1u, memory_order_release);
}

uint32_t clipboard_changes(const struct clipboard_area *a) {
    return atomic_load_explicit(&a->changes, memory_order_acquire);
}

uint32_t clipboard_take(const struct clipboard_area *a, char *out, uint32_t room, uint32_t *changes) {
    for (uint32_t i = 0; i < READER_TRIES; i++) {
        uint32_t before = clipboard_changes(a), there = a->length, n;
        if ((before & 1u) != 0) {
            continue;
        }
        there = there < CLIPBOARD_TEXT_MAX ? there : CLIPBOARD_TEXT_MAX;
        n = whole_characters(a->text, there < room ? there : room, there);
        memcpy(out, a->text, n);
        if (clipboard_changes(a) == before) {
            if (changes != NULL) {
                *changes = before;
            }
            return n;
        }
    }
    return 0;
}
