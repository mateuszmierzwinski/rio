#include "mixer.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096u

struct streams_area *mixer_attach(void) {
    size_t bytes = (sizeof(struct streams_area) + PAGE - 1u) / PAGE * PAGE;
    int fd = open(STREAMS_DEVICE, O_RDWR | O_CLOEXEC);
    struct streams_area *a = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
        close(fd); /* the mapping stays */
    }
    if (a == MAP_FAILED) {
        return NULL;
    }
    if (a->magic != STREAMS_MAGIC || a->version != STREAMS_VERSION) {
        munmap(a, bytes);
        errno = EPROTO;
        return NULL;
    }
    return a;
}

bool mixer_serving(const struct streams_area *a) {
    return atomic_load_explicit(&a->server, memory_order_relaxed) != 0;
}

uint32_t mixer_master(const struct streams_area *a) {
    return streams_level_percent(atomic_load_explicit(&a->master, memory_order_relaxed));
}

void mixer_set_master(struct streams_area *a, uint32_t percent) {
    atomic_store(&a->master, streams_level_word(percent));
}

uint32_t mixer_effect(const struct streams_area *a) {
    uint32_t word = atomic_load_explicit(&a->effect, memory_order_relaxed);
    return streams_effect(word) != NULL ? word - 1u : 0;
}

void mixer_set_effect(struct streams_area *a, uint32_t place) {
    if (place < STREAMS_EFFECTS) {
        atomic_store(&a->effect, place + 1u);
    }
}

/* A slot's name as text that can be shown: its printable ASCII up to the
 * first NUL or the field's end; "Program <pid>" when that is nothing. */
static void shown_name(const struct stream_slot *slot, char out[MIXER_NAME_ROOM]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < STREAMS_NAME_ROOM && slot->name[i] != '\0'; i++) {
        char ch = slot->name[i];
        out[n++] = ch >= 0x20 && ch <= 0x7e ? ch : '?';
    }
    out[n] = '\0';
    if (n == 0) {
        snprintf(out, MIXER_NAME_ROOM, "Program %u", slot->pid);
    }
}

uint32_t mixer_streams(const struct streams_area *a, struct mixer_stream *out, uint32_t room) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < STREAMS_SLOTS && n < room; i++) {
        const struct stream_slot *slot = &a->slot[i];
        if (atomic_load_explicit(&slot->state, memory_order_acquire) != STREAM_PLAYING) {
            continue;
        }
        out[n].slot = i;
        out[n].percent = streams_level_percent(atomic_load_explicit(&slot->volume, memory_order_relaxed));
        shown_name(slot, out[n].name);
        n++;
    }
    return n;
}

void mixer_set_stream(struct streams_area *a, uint32_t slot, uint32_t percent) {
    if (slot < STREAMS_SLOTS) {
        atomic_store(&a->slot[slot].volume, streams_level_word(percent));
    }
}
