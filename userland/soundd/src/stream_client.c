#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* program_invocation_short_name */
#endif
#include "stream_client.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define WAIT_NS 100000000L /* 100 ms: a wake is looked for, the server's life too */
#define PAGE 4096u

/* Sleeps while the word holds `seen`, shared across processes (not private). */
static void wait_on(_Atomic uint32_t *word, uint32_t seen) {
    struct timespec t = {0, WAIT_NS};
    (void)syscall(SYS_futex, word, FUTEX_WAIT, seen, &t, NULL, 0);
}

static int attach(struct stream_client *c, const char *device) {
    void *p;
    c->bytes = (sizeof *c->area + PAGE - 1u) / PAGE * PAGE;
    c->fd = open(device, O_RDWR | O_CLOEXEC);
    if (c->fd < 0) {
        return -1;
    }
    p = mmap(NULL, c->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, 0);
    if (p == MAP_FAILED) {
        return -1;
    }
    c->area = p;
    if (c->area->magic != STREAMS_MAGIC || c->area->version != STREAMS_VERSION ||
        atomic_load(&c->area->server) == 0) {
        errno = ENOENT;
        return -1;
    }
    return 0;
}

int stream_server_present(const char *device, uint32_t *rate, uint32_t *period_frames) {
    struct stream_client c = {.fd = -1};
    int r = attach(&c, device), saved = errno;
    if (r == 0) {
        *rate = c.area->rate, *period_frames = c.area->period_frames;
    }
    stream_close(&c);
    errno = saved;
    return r;
}

/* The first free slot, taken with a compare-and-swap so two programs never
 * take the same one. */
static struct stream_slot *claim(struct streams_area *a) {
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        uint32_t free_state = STREAM_FREE;
        if (atomic_compare_exchange_strong(&a->slot[i].state, &free_state, STREAM_CLAIMED)) {
            return &a->slot[i];
        }
    }
    errno = EBUSY;
    return NULL;
}

/* The slot named after this program, for a mixer to show. */
static void name_the_slot(struct stream_slot *slot) {
    memset(slot->name, 0, sizeof slot->name);
    strncpy(slot->name, program_invocation_short_name, sizeof slot->name - 1u);
}

int stream_open(struct stream_client *c, const char *device, uint32_t rate, uint32_t channels, float gain) {
    memset(c, 0, sizeof *c);
    c->fd = -1;
    if (rate < 8000u || rate > 192000u || (channels != 1u && channels != 2u)) {
        errno = EINVAL;
        return -1;
    }
    if (attach(c, device) == 0) {
        c->slot = claim(c->area);
    }
    if (c->slot == NULL) {
        int saved = errno;
        stream_close(c);
        errno = saved;
        return -1;
    }
    c->slot->pid = (uint32_t)getpid(), c->slot->rate = rate, c->slot->channels = channels, c->slot->gain = gain;
    name_the_slot(c->slot);
    atomic_store(&c->slot->volume, 0u); /* the program before us in this slot may have been turned down */
    c->channels = channels;
    atomic_store(&c->slot->written, 0u);
    atomic_store(&c->slot->read, 0u);
    atomic_store(&c->slot->paused, 0u);
    atomic_store_explicit(&c->slot->state, STREAM_PLAYING, memory_order_release);
    return 0;
}

uint32_t stream_write_some(struct stream_client *c, const int16_t *frames, uint32_t n) {
    uint32_t written = atomic_load_explicit(&c->slot->written, memory_order_relaxed);
    uint32_t room = STREAMS_RING_FRAMES - (written - atomic_load_explicit(&c->slot->read, memory_order_acquire));
    uint32_t take = n < room ? n : room;
    for (uint32_t i = 0; i < take; i++) {
        int16_t *f = &c->slot->ring[(size_t)((written + i) % STREAMS_RING_FRAMES) * 2u];
        f[0] = frames[(size_t)i * c->channels];
        f[1] = c->channels == 2u ? frames[(size_t)i * 2u + 1u] : f[0];
    }
    atomic_store_explicit(&c->slot->written, written + take, memory_order_release);
    return take;
}

int stream_write(struct stream_client *c, const int16_t *frames, uint32_t n) {
    uint32_t idle = 0;
    while (n > 0) {
        uint32_t seen = atomic_load(&c->slot->space_wake), done = stream_write_some(c, frames, n);
        frames += (size_t)done * c->channels, n -= done;
        if (done == 0) {
            if (atomic_load(&c->area->server) == 0 && ++idle > 10u) {
                return -1;
            }
            wait_on(&c->slot->space_wake, seen);
        }
    }
    return 0;
}

uint32_t stream_queued(const struct stream_client *c) {
    return atomic_load_explicit(&c->slot->written, memory_order_acquire) -
           atomic_load_explicit(&c->slot->read, memory_order_acquire);
}

void stream_pause(struct stream_client *c, int paused) {
    atomic_store_explicit(&c->slot->paused, paused != 0 ? 1u : 0u, memory_order_release);
}

void stream_flush(struct stream_client *c) {
    atomic_fetch_add_explicit(&c->slot->flushes, 1u, memory_order_acq_rel);
}

void stream_drain(struct stream_client *c, double seconds) {
    struct timespec t = {0, 10000000L}; /* 10 ms a look */
    for (long looks = (long)(seconds * 100.0); looks > 0; looks--) {
        if (atomic_load(&c->slot->written) == atomic_load(&c->slot->read)) {
            return;
        }
        nanosleep(&t, NULL);
    }
}

void stream_close(struct stream_client *c) {
    if (c->slot != NULL) {
        atomic_store_explicit(&c->slot->state, STREAM_CLOSED, memory_order_release);
    }
    if (c->area != NULL) {
        munmap(c->area, c->bytes);
    }
    if (c->fd >= 0) {
        close(c->fd);
    }
    c->slot = NULL, c->area = NULL, c->fd = -1;
}
