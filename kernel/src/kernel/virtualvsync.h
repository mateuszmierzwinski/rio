/* virtualvsync — the virtual output's vsyncs (Matt, 2026-12-26).
 *
 * With no monitor the display controller is stopped and raises no vsync,
 * and whoever shows pictures through the display card waits for one. A
 * kernel thread makes them instead, at the mode's rate, for as long as the
 * display says its virtual output stands in; with a monitor showing, it
 * looks four times a second whether that is still so and makes none.
 *
 * The thread runs with the kernel lock, like every kernel thread, which is
 * what the vsync book asks of a writer while the interrupt is held.
 */
#ifndef MINIKERN_KERNEL_VIRTUALVSYNC_H
#define MINIKERN_KERNEL_VIRTUALVSYNC_H

#include <stdbool.h>
#include <stdint.h>

struct virtualvsync_ports {
    bool (*wanted)(void);            /* the virtual output stands in now */
    uint64_t (*period_ns)(void);     /* the mode's frame; 0 while there is none */
    void (*vsync)(uint64_t now_ns);  /* one vsync, counted by the display */
};

/* Starts the thread. KERR_INVAL for a port missing; the scheduler's answer
 * when the thread could not be made. */
int virtualvsync_start(const struct virtualvsync_ports *ports);

/* Makes none while `quiet` (a snapshot being taken), whatever is wanted. */
void virtualvsync_quiet(bool quiet);

/* How many it made so far. */
uint64_t virtualvsync_made(void);

#endif
