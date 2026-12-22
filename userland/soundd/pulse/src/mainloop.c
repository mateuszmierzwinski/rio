/* mainloop — PulseAudio's plain mainloop (plan E3.4): the loop run by the
 * program's own thread, one pass at a time. */
#include <stdlib.h>

#include "internal.h"

struct pa_mainloop {
    struct loop loop;
};

pa_mainloop *pa_mainloop_new(void) {
    pa_mainloop *m = calloc(1, sizeof *m);
    if (m != NULL && loop_init(&m->loop, m) != 0) {
        free(m);
        return NULL;
    }
    return m;
}

void pa_mainloop_free(pa_mainloop *m) {
    if (m != NULL) {
        loop_destroy(&m->loop);
        free(m);
    }
}

int pa_mainloop_iterate(pa_mainloop *m, int block, int *retval) {
    int r = loop_iterate(&m->loop, block != 0);
    if (r < 0 && retval != NULL) {
        *retval = m->loop.retval;
    }
    return r;
}

int pa_mainloop_run(pa_mainloop *m, int *retval) {
    int r;
    while ((r = pa_mainloop_iterate(m, 1, retval)) >= 0) {
    }
    return r;
}

pa_mainloop_api *pa_mainloop_get_api(pa_mainloop *m) { return &m->loop.api; }

void pa_mainloop_quit(pa_mainloop *m, int retval) { m->loop.api.quit(&m->loop.api, retval); }

void pa_mainloop_wakeup(pa_mainloop *m) { loop_wakeup(&m->loop); }

struct once {
    void (*callback)(pa_mainloop_api *m, void *userdata);
    void *userdata;
};

static void run_once(pa_mainloop_api *api, pa_defer_event *e, void *userdata) {
    struct once *o = userdata;
    api->defer_free(e);
    o->callback(api, o->userdata);
    free(o);
}

void pa_mainloop_api_once(pa_mainloop_api *m, void (*callback)(pa_mainloop_api *m, void *userdata), void *userdata) {
    struct once *o = malloc(sizeof *o);
    if (o == NULL) {
        abort(); /* as pa_xmalloc: the api offers no failure here */
    }
    *o = (struct once){callback, userdata};
    m->defer_new(m, run_once, o);
}
