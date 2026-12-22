/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_MAINLOOP_H
#define RIO_PULSE_MAINLOOP_H

#include <pulse/mainloop-api.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_mainloop pa_mainloop;

pa_mainloop *pa_mainloop_new(void);
void pa_mainloop_free(pa_mainloop *m);
/* One pass: waits for the next event (block nonzero) and dispatches; the number dispatched, or negative after quit. */
int pa_mainloop_iterate(pa_mainloop *m, int block, int *retval);
int pa_mainloop_run(pa_mainloop *m, int *retval);
pa_mainloop_api *pa_mainloop_get_api(pa_mainloop *m);
void pa_mainloop_quit(pa_mainloop *m, int retval);
void pa_mainloop_wakeup(pa_mainloop *m);

#ifdef __cplusplus
}
#endif

#endif
