#include "fake_soundd.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static struct streams_area *area;
static pthread_t thread;
static atomic_bool running;
static uint32_t flushes_seen[STREAMS_SLOTS];

/* One slot's period: a flush honoured, nothing taken while paused, a closed
 * and drained slot freed. */
static void serve(struct stream_slot *s, uint32_t i) {
    uint32_t state = atomic_load(&s->state), avail, take;
    if (state != STREAM_PLAYING && state != STREAM_CLOSED) {
        return;
    }
    if (atomic_load(&s->flushes) != flushes_seen[i]) {
        flushes_seen[i] = atomic_load(&s->flushes);
        atomic_store(&s->read, atomic_load(&s->written));
    }
    avail = atomic_load(&s->written) - atomic_load(&s->read);
    take = atomic_load(&s->paused) != 0 ? 0u : avail < 480u ? avail : 480u;
    atomic_fetch_add(&s->read, take);
    if (state == STREAM_CLOSED && avail == take) {
        flushes_seen[i] = atomic_load(&s->flushes);
        atomic_store(&s->state, STREAM_FREE);
    }
}

static void *run(void *unused) {
    struct timespec period = {0, 10000000L};
    (void)unused;
    while (atomic_load(&running)) {
        for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
            serve(&area->slot[i], i);
        }
        nanosleep(&period, NULL);
    }
    return NULL;
}

struct streams_area *fake_soundd_start(const char *path) {
    size_t bytes = (sizeof *area + 4095u) / 4096u * 4096u;
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || ftruncate(fd, (off_t)bytes) != 0) {
        return NULL;
    }
    area = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (area == MAP_FAILED) {
        return NULL;
    }
    area->magic = STREAMS_MAGIC, area->version = STREAMS_VERSION, area->rate = 48000, area->period_frames = 480;
    atomic_store(&area->server, (uint32_t)getpid());
    atomic_store(&running, true);
    pthread_create(&thread, NULL, run, NULL);
    return area;
}

void fake_soundd_stop(bool clear_server) {
    if (atomic_exchange(&running, false)) {
        pthread_join(thread, NULL);
    }
    if (clear_server) {
        atomic_store(&area->server, 0u);
    }
}
