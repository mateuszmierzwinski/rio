/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_THREAD_MAINLOOP_H
#define RIO_PULSE_THREAD_MAINLOOP_H

#include <pulse/mainloop-api.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_threaded_mainloop pa_threaded_mainloop;

pa_threaded_mainloop *pa_threaded_mainloop_new(void);
void pa_threaded_mainloop_free(pa_threaded_mainloop *m);
int pa_threaded_mainloop_start(pa_threaded_mainloop *m);
void pa_threaded_mainloop_stop(pa_threaded_mainloop *m);
void pa_threaded_mainloop_lock(pa_threaded_mainloop *m);
void pa_threaded_mainloop_unlock(pa_threaded_mainloop *m);
void pa_threaded_mainloop_wait(pa_threaded_mainloop *m);
void pa_threaded_mainloop_signal(pa_threaded_mainloop *m, int wait_for_accept);
void pa_threaded_mainloop_accept(pa_threaded_mainloop *m);
int pa_threaded_mainloop_get_retval(const pa_threaded_mainloop *m);
pa_mainloop_api *pa_threaded_mainloop_get_api(pa_threaded_mainloop *m);
int pa_threaded_mainloop_in_thread(pa_threaded_mainloop *m);
void pa_threaded_mainloop_set_name(pa_threaded_mainloop *m, const char *name);
void pa_threaded_mainloop_once_unlocked(pa_threaded_mainloop *m, void (*callback)(pa_threaded_mainloop *m, void *userdata),
                                        void *userdata);

#ifdef __cplusplus
}
#endif

#endif
