/* thread_mainloop — PulseAudio's threaded mainloop (plan E3.4): the loop run
 * on its own thread, under one recursive lock the program also takes around
 * every call it makes; wait and signal on a condition of that lock. */
#include <pthread.h>
#include <stdlib.h>

#include "internal.h"

struct pa_threaded_mainloop {
    struct loop loop;
    pthread_mutex_t mu; /* recursive: protects everything of this loop's */
    pthread_cond_t cond, accept_cond;
    pthread_t thread;
    bool running;
    int waiting_for_accept;
};

static void release(void *owner) { pthread_mutex_unlock(&((pa_threaded_mainloop *)owner)->mu); }

static void acquire(void *owner) { pthread_mutex_lock(&((pa_threaded_mainloop *)owner)->mu); }

static int init_lock(pa_threaded_mainloop *m) {
    pthread_mutexattr_t a;
    int r;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    r = pthread_mutex_init(&m->mu, &a);
    pthread_mutexattr_destroy(&a);
    return r;
}

pa_threaded_mainloop *pa_threaded_mainloop_new(void) {
    pa_threaded_mainloop *m = calloc(1, sizeof *m);
    if (m == NULL) {
        return NULL;
    }
    if (loop_init(&m->loop, m) != 0 || init_lock(m) != 0) {
        free(m);
        return NULL;
    }
    pthread_cond_init(&m->cond, NULL);
    pthread_cond_init(&m->accept_cond, NULL);
    m->loop.lock = (struct loop_lock){.release = release, .acquire = acquire, .owner = m};
    return m;
}

/* The loop's thread: owns the lock except while it waits for events; ends
 * when the loop is told to quit (pa_threaded_mainloop_stop joins it). */
static void *run(void *self) {
    pa_threaded_mainloop *m = self;
    pthread_mutex_lock(&m->mu);
    while (loop_iterate(&m->loop, true) >= 0) {
    }
    pthread_mutex_unlock(&m->mu);
    return NULL;
}

int pa_threaded_mainloop_start(pa_threaded_mainloop *m) {
    if (m == NULL || m->running) {
        return -1;
    }
    m->loop.quit = false;
    if (pthread_create(&m->thread, NULL, run, m) != 0) {
        return -1;
    }
    m->running = true;
    return 0;
}

void pa_threaded_mainloop_stop(pa_threaded_mainloop *m) {
    if (m == NULL || !m->running || pa_threaded_mainloop_in_thread(m)) {
        return; /* stopping from the loop's own thread would wait for itself */
    }
    pthread_mutex_lock(&m->mu);
    m->loop.api.quit(&m->loop.api, 0);
    pthread_mutex_unlock(&m->mu);
    pthread_join(m->thread, NULL);
    m->running = false;
}

void pa_threaded_mainloop_free(pa_threaded_mainloop *m) {
    if (m == NULL) {
        return;
    }
    pa_threaded_mainloop_stop(m);
    loop_destroy(&m->loop);
    pthread_cond_destroy(&m->cond);
    pthread_cond_destroy(&m->accept_cond);
    pthread_mutex_destroy(&m->mu);
    free(m);
}

void pa_threaded_mainloop_lock(pa_threaded_mainloop *m) { pthread_mutex_lock(&m->mu); }

void pa_threaded_mainloop_unlock(pa_threaded_mainloop *m) { pthread_mutex_unlock(&m->mu); }

void pa_threaded_mainloop_wait(pa_threaded_mainloop *m) { pthread_cond_wait(&m->cond, &m->mu); }

void pa_threaded_mainloop_signal(pa_threaded_mainloop *m, int wait_for_accept) {
    pthread_cond_broadcast(&m->cond);
    if (wait_for_accept != 0) {
        m->waiting_for_accept++;
        while (m->waiting_for_accept > 0) {
            pthread_cond_wait(&m->accept_cond, &m->mu);
        }
    }
}

void pa_threaded_mainloop_accept(pa_threaded_mainloop *m) {
    m->waiting_for_accept--;
    pthread_cond_signal(&m->accept_cond);
}

int pa_threaded_mainloop_get_retval(const pa_threaded_mainloop *m) { return m->loop.retval; }

pa_mainloop_api *pa_threaded_mainloop_get_api(pa_threaded_mainloop *m) { return &m->loop.api; }

int pa_threaded_mainloop_in_thread(pa_threaded_mainloop *m) {
    return m != NULL && m->running && pthread_equal(pthread_self(), m->thread) != 0;
}

void pa_threaded_mainloop_set_name(pa_threaded_mainloop *m, const char *name) {
    (void)m, (void)name; /* the thread keeps its default name */
}

struct once_unlocked {
    pa_threaded_mainloop *m;
    void (*callback)(pa_threaded_mainloop *m, void *userdata);
    void *userdata;
};

static void run_unlocked(pa_mainloop_api *api, void *userdata) {
    struct once_unlocked *o = userdata;
    (void)api;
    pthread_mutex_unlock(&o->m->mu);
    o->callback(o->m, o->userdata);
    pthread_mutex_lock(&o->m->mu);
    free(o);
}

void pa_threaded_mainloop_once_unlocked(pa_threaded_mainloop *m, void (*callback)(pa_threaded_mainloop *m, void *userdata),
                                        void *userdata) {
    struct once_unlocked *o = malloc(sizeof *o);
    if (o == NULL) {
        abort(); /* as pa_xmalloc: the api offers no failure here */
    }
    *o = (struct once_unlocked){m, callback, userdata};
    pa_mainloop_api_once(&m->loop.api, run_unlocked, o);
}
