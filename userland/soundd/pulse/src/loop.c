/* loop — the event loop under both mainloops (plan E3.4): io, time and defer
 * events, PulseAudio's mainloop api table over them, and one pass of waiting
 * and dispatching. A freed event is marked dead and unlinked after the pass,
 * so a callback may free any event, its own included. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "internal.h"

#define LOOP_POLL_MAX 64u

static struct loop_event *event_new(struct loop *l, enum loop_kind kind, void *userdata) {
    struct loop_event *e = calloc(1, sizeof(struct pa_io_event));
    if (e == NULL) {
        abort(); /* as pa_xmalloc: PulseAudio's api offers no failure here */
    }
    e->loop = l, e->kind = kind, e->userdata = userdata, e->fd = -1, e->next = l->events;
    l->events = e;
    loop_wakeup(l);
    return e;
}

/* The monotonic deadline a program's timeval names: monotonic itself when it
 * carries the rtclock bit, wall-clock time otherwise. */
static pa_usec_t deadline_of(const struct timeval *tv) {
    struct timeval t = *tv;
    pa_usec_t now_wall;
    if (((unsigned long)t.tv_usec & RIO_TIMEVAL_RTCLOCK) != 0) {
        t.tv_usec = (suseconds_t)((unsigned long)t.tv_usec & ~(unsigned long)RIO_TIMEVAL_RTCLOCK);
        return pa_timeval_load(&t);
    }
    now_wall = pa_timeval_load(pa_gettimeofday(&(struct timeval){0, 0}));
    return pa_rtclock_now() + (pa_timeval_load(&t) > now_wall ? pa_timeval_load(&t) - now_wall : 0u);
}

static void event_free(struct loop_event *e) {
    if (e->dead) {
        return;
    }
    e->dead = true, e->loop->swept = false;
    if (e->destroy.io != NULL) {
        switch (e->kind) {
        case LOOP_IO: e->destroy.io(&e->loop->api, (pa_io_event *)e, e->userdata); break;
        case LOOP_TIME: e->destroy.time(&e->loop->api, (pa_time_event *)e, e->userdata); break;
        case LOOP_DEFER: e->destroy.defer(&e->loop->api, (pa_defer_event *)e, e->userdata); break;
        }
    }
}

static pa_io_event *io_new(pa_mainloop_api *a, int fd, pa_io_event_flags_t events, pa_io_event_cb_t cb,
                           void *userdata) {
    struct loop_event *e = event_new(loop_of(a), LOOP_IO, userdata);
    e->fd = fd, e->events = events, e->cb.io = cb, e->enabled = true;
    return (pa_io_event *)e;
}

static void io_enable(pa_io_event *e, pa_io_event_flags_t events) {
    e->ev.events = events;
    loop_wakeup(e->ev.loop);
}

static void io_free(pa_io_event *e) { event_free(&e->ev); }

static void io_set_destroy(pa_io_event *e, pa_io_event_destroy_cb_t cb) { e->ev.destroy.io = cb; }

static void time_restart(pa_time_event *e, const struct timeval *tv) {
    e->ev.enabled = tv != NULL;
    if (tv != NULL) {
        e->ev.tv = *tv, e->ev.deadline = deadline_of(tv);
    }
    loop_wakeup(e->ev.loop);
}

static pa_time_event *time_new(pa_mainloop_api *a, const struct timeval *tv, pa_time_event_cb_t cb, void *userdata) {
    struct loop_event *e = event_new(loop_of(a), LOOP_TIME, userdata);
    e->cb.time = cb;
    time_restart((pa_time_event *)e, tv);
    return (pa_time_event *)e;
}

static void time_free(pa_time_event *e) { event_free(&e->ev); }

static void time_set_destroy(pa_time_event *e, pa_time_event_destroy_cb_t cb) { e->ev.destroy.time = cb; }

static pa_defer_event *defer_new(pa_mainloop_api *a, pa_defer_event_cb_t cb, void *userdata) {
    struct loop_event *e = event_new(loop_of(a), LOOP_DEFER, userdata);
    e->cb.defer = cb, e->enabled = true;
    return (pa_defer_event *)e;
}

static void defer_enable(pa_defer_event *e, int b) {
    e->ev.enabled = b != 0;
    loop_wakeup(e->ev.loop);
}

static void defer_free(pa_defer_event *e) { event_free(&e->ev); }

static void defer_set_destroy(pa_defer_event *e, pa_defer_event_destroy_cb_t cb) { e->ev.destroy.defer = cb; }

static void quit(pa_mainloop_api *a, int retval) {
    struct loop *l = loop_of(a);
    l->quit = true, l->retval = retval;
    loop_wakeup(l);
}

static const pa_mainloop_api api_table = {
    .io_new = io_new, .io_enable = io_enable, .io_free = io_free, .io_set_destroy = io_set_destroy,
    .time_new = time_new, .time_restart = time_restart, .time_free = time_free,
    .time_set_destroy = time_set_destroy, .defer_new = defer_new, .defer_enable = defer_enable,
    .defer_free = defer_free, .defer_set_destroy = defer_set_destroy, .quit = quit,
};

struct loop *loop_of(pa_mainloop_api *api) {
    return (struct loop *)api; /* the api table is the loop's first member */
}

int loop_init(struct loop *l, void *owner_api_userdata) {
    memset(l, 0, sizeof *l);
    l->api = api_table, l->api.userdata = owner_api_userdata, l->swept = true;
    if (pipe2(l->wake, O_CLOEXEC | O_NONBLOCK) != 0) {
        return -1;
    }
    return 0;
}

/* Events marked dead, unlinked and let go. */
static void sweep(struct loop *l) {
    struct loop_event **at = &l->events;
    while (*at != NULL) {
        struct loop_event *e = *at;
        if (e->dead) {
            *at = e->next;
            free(e);
        } else {
            at = &e->next;
        }
    }
    l->swept = true;
}

void loop_destroy(struct loop *l) {
    for (struct loop_event *e = l->events; e != NULL; e = e->next) {
        event_free(e);
    }
    sweep(l);
    close(l->wake[0]);
    close(l->wake[1]);
}

void loop_wakeup(struct loop *l) {
    ssize_t n = write(l->wake[1], "w", 1);
    (void)n; /* a full pipe already wakes the loop */
}

static int run_defers(struct loop *l) {
    int ran = 0;
    for (struct loop_event *e = l->events; e != NULL; e = e->next) {
        if (e->kind == LOOP_DEFER && e->enabled && !e->dead) {
            e->cb.defer(&l->api, (pa_defer_event *)e, e->userdata);
            ran++;
        }
    }
    return ran;
}

/* Milliseconds until the first armed time event (-1: none, so forever). */
static int timeout_ms(const struct loop *l) {
    pa_usec_t now = pa_rtclock_now(), first = PA_USEC_INVALID;
    for (const struct loop_event *e = l->events; e != NULL; e = e->next) {
        if (e->kind == LOOP_TIME && e->enabled && !e->dead && e->deadline < first) {
            first = e->deadline;
        }
    }
    if (first == PA_USEC_INVALID) {
        return -1;
    }
    return first <= now ? 0 : (int)((first - now + 999u) / 1000u);
}

static short poll_events_of(pa_io_event_flags_t f) {
    return (short)(((f & PA_IO_EVENT_INPUT) != 0 ? POLLIN : 0) | ((f & PA_IO_EVENT_OUTPUT) != 0 ? POLLOUT : 0));
}

static pa_io_event_flags_t flags_of(short revents) {
    return (pa_io_event_flags_t)(((revents & POLLIN) != 0 ? PA_IO_EVENT_INPUT : 0) |
                                 ((revents & POLLOUT) != 0 ? PA_IO_EVENT_OUTPUT : 0) |
                                 ((revents & POLLHUP) != 0 ? PA_IO_EVENT_HANGUP : 0) |
                                 ((revents & (POLLERR | POLLNVAL)) != 0 ? PA_IO_EVENT_ERROR : 0));
}

/* The wake pipe first, then each live io event's descriptor; how many. */
static nfds_t gather(struct loop *l, struct pollfd *fds, struct loop_event **owners) {
    nfds_t n = 1;
    fds[0] = (struct pollfd){.fd = l->wake[0], .events = POLLIN};
    for (struct loop_event *e = l->events; e != NULL && n < LOOP_POLL_MAX; e = e->next) {
        if (e->kind == LOOP_IO && !e->dead) {
            owners[n] = e;
            fds[n++] = (struct pollfd){.fd = e->fd, .events = poll_events_of(e->events)};
        }
    }
    return n;
}

static int dispatch_io(struct loop *l, const struct pollfd *fds, struct loop_event *const *owners, nfds_t n) {
    char drain[64];
    int ran = 0;
    if (fds[0].revents != 0) {
        while (read(l->wake[0], drain, sizeof drain) > 0) {
        }
    }
    for (nfds_t i = 1; i < n; i++) {
        if (fds[i].revents != 0 && !owners[i]->dead) {
            owners[i]->cb.io(&l->api, (pa_io_event *)owners[i], owners[i]->fd, flags_of(fds[i].revents),
                             owners[i]->userdata);
            ran++;
        }
    }
    return ran;
}

/* Due time events, each disarmed before its callback (it may arm itself again). */
static int dispatch_time(struct loop *l) {
    pa_usec_t now = pa_rtclock_now();
    int ran = 0;
    for (struct loop_event *e = l->events; e != NULL; e = e->next) {
        if (e->kind == LOOP_TIME && e->enabled && !e->dead && e->deadline <= now) {
            e->enabled = false;
            e->cb.time(&l->api, (pa_time_event *)e, &e->tv, e->userdata);
            ran++;
        }
    }
    return ran;
}

static int wait_for_events(struct loop *l, struct pollfd *fds, nfds_t n, int timeout) {
    int r;
    if (l->lock.release != NULL) {
        l->lock.release(l->lock.owner);
    }
    r = poll(fds, n, timeout);
    if (l->lock.acquire != NULL) {
        l->lock.acquire(l->lock.owner);
    }
    return r < 0 && errno != EINTR ? -1 : 0;
}

int loop_iterate(struct loop *l, bool block) {
    struct pollfd fds[LOOP_POLL_MAX];
    struct loop_event *owners[LOOP_POLL_MAX] = {0};
    int ran;
    nfds_t n;
    if (l->quit) {
        return -1;
    }
    ran = run_defers(l);
    n = gather(l, fds, owners);
    if (wait_for_events(l, fds, n, ran != 0 || !block || l->quit ? 0 : timeout_ms(l)) != 0) {
        return -1;
    }
    ran += dispatch_io(l, fds, owners, n) + dispatch_time(l);
    if (!l->swept) {
        sweep(l);
    }
    return l->quit ? -1 : ran;
}
