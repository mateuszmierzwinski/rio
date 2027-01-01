/* The vDSO's two pages, as the kernel keeps them (plan K7.2).
 *
 * `arch/riscv/vdso.S` is the image: a shared object whose
 * `__vdso_clock_gettime` reads the time in user mode. It reads the page
 * before it, `struct vvar`, which the kernel keeps: the wall clock's epoch
 * and the counter's rate. Both are one frame each for the whole machine,
 * mapped read-only into every program below its signal trampoline
 * (`uspace.c`), and named to the program by AT_SYSINFO_EHDR.
 *
 * `minikern.novdso` is the control: no pages, and AT_SYSINFO_EHDR 0.
 */
#ifndef MINIKERN_KERNEL_VDSO_H
#define MINIKERN_KERNEL_VDSO_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"
#include "kernel/wallclock.h"

/* The page the image reads. Its offsets are written in vdso.S too. */
struct vvar {
    struct wallclock_view clock; /* 0..31 */
    uint64_t frequency;          /* 32: the counter's ticks a second */
    uint64_t coarse_ns;          /* 40: a recent time since boot, for the coarse clocks */
    uint64_t counter_offset;     /* 48: added to the counter's reading (a restored kernel's: `vdso_note_offset`) */
};

/* Takes the two frames, copies the image, starts keeping the epoch in the
 * data page. KERR_NOMEM without frames; then there is no vDSO. */
int vdso_install(void);

/* The time since boot now, for the page's coarse time: told at every
 * return to a program and by the housekeeping beat, from any hart and with
 * no lock. The page's time only goes forward. */
void vdso_note_time(uint64_t now_ns);

/* The counter's offset changed (a restore: `timer_continue_from`): the page
 * says it from here on, so that the clocks programs read themselves agree
 * with the kernel's. Without it every such clock fell back to the time
 * since the reboot after a restore, and a wall clock set after one stood
 * still until the counter caught up with the snapshot's (2027-01-01). */
void vdso_note_offset(uint64_t counter_ticks);

/* The frames to map: the data page and, after it, the image. False when
 * there is no vDSO. */
bool vdso_frames(phys_t *data, phys_t *image);

#endif
