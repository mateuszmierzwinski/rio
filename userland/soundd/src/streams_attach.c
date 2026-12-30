#include "streams_attach.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/futex.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define PAGE 4096u

static void wake(_Atomic uint32_t *word) {
    (void)syscall(SYS_futex, word, FUTEX_WAKE, INT_MAX, NULL, NULL, 0); /* shared: not private */
}

static bool alive(uint32_t pid) {
    return pid != 0 && (kill((pid_t)pid, 0) == 0 || errno == EPERM);
}

/* Whether the parameters' counter moved since it was last acted on; it is
 * then acted on now. */
static bool params_moved(struct streams_server *s) {
    uint32_t serial = atomic_load_explicit(&s->area->effect_params_serial, memory_order_acquire);
    bool moved = serial != s->params_seen;
    s->params_seen = serial;
    s->params_rest = 0;
    return moved;
}

/* The effect asked for by `word` handed to the server, with whether the
 * parameter words are meant for it. What plays afterwards is said: another
 * effect by its own word; the one asked for, started at its defaults, by
 * the words becoming its own (unless a mixer has claimed them since). */
static void ask_for_the_effect(struct streams_server *s, uint32_t word) {
    uint32_t meant = atomic_load_explicit(&s->area->effect_params_for, memory_order_acquire);
    const char *asked = streams_effect(word), *played = s->effect(s->effect_ctx, asked, meant == word);
    if (strcmp(played, asked) != 0) {
        streams_say_effect(s, played);
    } else if (meant != word) {
        (void)atomic_compare_exchange_strong(&s->area->effect_params_for, &meant, word);
    }
}

/* The effect word followed: a new one that names an effect is asked for
 * once; one that names none is put back as it was. True when it was new. */
static bool follow_the_effect(struct streams_server *s) {
    uint32_t word = atomic_load_explicit(&s->area->effect, memory_order_relaxed);
    if (word == s->effect_seen) {
        return false;
    }
    if (streams_effect(word) == NULL) {
        atomic_store(&s->area->effect, s->effect_seen);
        return false;
    }
    s->effect_seen = word;
    (void)params_moved(s); /* whatever was stored up to now is taken, or passed over, with the effect */
    if (s->effect != NULL) {
        ask_for_the_effect(s, word);
    }
    return true;
}

/* Whether the parameter words are meant for the effect that plays. */
static bool params_are_ours(const struct streams_server *s) {
    return atomic_load_explicit(&s->area->effect_params_for, memory_order_acquire) == s->effect_seen;
}

/* The parameters followed, now and then (STREAMS_PARAMS_EVERY). */
static void follow_the_params(struct streams_server *s) {
    if (++s->params_rest >= STREAMS_PARAMS_EVERY && params_moved(s) && params_are_ours(s) && s->params != NULL) {
        s->params(s->effect_ctx);
    }
}

static void tend(void *ctx) {
    struct streams_server *s = ctx;
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        stream_source_tend(&s->source[i], alive);
    }
    streams_follow(s);
}

void streams_follow(struct streams_server *s) {
    if (!follow_the_effect(s)) {
        follow_the_params(s);
    }
}

void streams_read_params(const struct streams_server *s, uint32_t words[STREAMS_EFFECT_PARAMS]) {
    for (uint32_t i = 0; i < STREAMS_EFFECT_PARAMS; i++) {
        words[i] = atomic_load_explicit(&s->area->effect_param[i], memory_order_relaxed);
    }
}

void streams_say_params(struct streams_server *s, const uint32_t read[STREAMS_EFFECT_PARAMS],
                        const uint32_t played[STREAMS_EFFECT_PARAMS]) {
    for (uint32_t i = 0; i < STREAMS_EFFECT_PARAMS; i++) {
        uint32_t expected = read[i];
        (void)atomic_compare_exchange_strong(&s->area->effect_param[i], &expected, played[i]);
    }
}

void streams_say_effect(struct streams_server *s, const char *algorithm) {
    for (uint32_t word = 1; word <= STREAMS_EFFECTS; word++) {
        if (strcmp(streams_effect(word), algorithm) == 0) {
            s->effect_seen = word;
            atomic_store(&s->area->effect_params_for, word);
            atomic_store(&s->area->effect, word);
        }
    }
}

/* The header as a server that has just started finds it: every slot free (a
 * previous server's programs are gone with it), its own numbers. */
static void reset(struct streams_area *a, uint32_t rate, uint32_t period_frames) {
    memset(a, 0, sizeof *a);
    a->magic = STREAMS_MAGIC, a->version = STREAMS_VERSION, a->rate = rate, a->period_frames = period_frames;
    atomic_store(&a->server, (uint32_t)getpid());
}

static int attach(struct streams_server *s) {
    void *p;
    s->bytes = (sizeof *s->area + PAGE - 1u) / PAGE * PAGE;
    s->fd = open(STREAMS_DEVICE, O_RDWR | O_CLOEXEC);
    if (s->fd < 0) {
        return -1;
    }
    p = mmap(NULL, s->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, 0);
    if (p == MAP_FAILED) {
        return -1;
    }
    s->area = p;
    return 0;
}

int streams_serve(struct streams_server *s, struct engine *e, uint32_t rate, uint32_t period_frames) {
    memset(s, 0, sizeof *s);
    s->fd = -1;
    if (attach(s) != 0) {
        return -1;
    }
    reset(s->area, rate, period_frames);
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        stream_source_init(&s->source[i], s->area, i, rate, wake);
        if (engine_add_source(e, &s->source[i].source) != 0) {
            errno = ENOSPC;
            return -1;
        }
    }
    e->between = tend, e->between_ctx = s;
    return 0;
}

void streams_stop(struct streams_server *s) {
    if (s->area != NULL) {
        atomic_store(&s->area->server, 0u);
        munmap(s->area, s->bytes);
    }
    if (s->fd >= 0) {
        close(s->fd);
    }
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        stream_source_free(&s->source[i]);
    }
    s->area = NULL, s->fd = -1;
}
