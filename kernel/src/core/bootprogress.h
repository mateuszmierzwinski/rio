/* bootprogress — how far the boot is, for the boot screen's bar (Matt,
 * 2026-12-23: real progress, not a pill going back and forth).
 *
 * The screen comes on late in the kernel's own start, so what it can show is
 * what follows: the network, then the programs init starts, until the
 * desktop takes the display. Nobody knows how many programs a boot starts,
 * so each one moves the bar a share of what is left: it always advances,
 * never arrives early, and never goes back. What is shown follows the
 * target a part of the way each step, so the bar glides.
 *
 * Pure: no clock, no device. In 1/1000 of the bar (BOOTPROGRESS_DONE). */
#ifndef MINIKERN_CORE_BOOTPROGRESS_H
#define MINIKERN_CORE_BOOTPROGRESS_H

#include <stdint.h>

#define BOOTPROGRESS_DONE 1000u
#define BOOTPROGRESS_SCREEN_ON 80u     /* the display is lit: the bar's first dot */
#define BOOTPROGRESS_NETWORK_UP 300u   /* the network answered, or was given up on */
#define BOOTPROGRESS_PROGRAMS_END 960u /* where started programs can bring it; the rest is the desktop's */

struct bootprogress {
    uint32_t target; /* how far the boot is */
    uint32_t shown;  /* how far the bar is: behind the target, catching up */
};

/* The boot is at least `permille` far (more than DONE is DONE). A mark
 * behind where it already is changes nothing. */
void bootprogress_reach(struct bootprogress *p, uint32_t permille);

/* One more program started: an eighth of what is left to PROGRAMS_END, and
 * at least 1 while anything is left. */
void bootprogress_program_started(struct bootprogress *p);

/* One step of the bar towards the target (a third of the way, at least 1):
 * what to show now. */
uint32_t bootprogress_step(struct bootprogress *p);

#endif
