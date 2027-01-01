/* pcsample — where the processors are when the timer ticks: a sampling
 * profiler for a whole machine (the Firefox investigation, 2027-01-01).
 *
 * While it is on, every timer interrupt leaves one sample: the program
 * counter it interrupted, whether that was a program or the kernel, and the
 * process and thread. Read back, each sample says which mapping of the
 * process the counter lay in and where in that mapping's file, so a script
 * on another machine can name the library and the function. It costs a few
 * stores a tick while on and one load while off.
 *
 *   echo 1 > /proc/pcsamples     on, from an empty buffer
 *   echo 0 > /proc/pcsamples     off; the samples stay to be read
 *   echo p7 > /proc/pcsamples    the page the next read gives (64 samples a page)
 *   cat /proc/pcsamples          "pid tid pc place offset file": place `k` the
 *                                kernel, `f` a file's mapping (offset is into
 *                                the file, file tells files apart), `a` memory
 *                                of no file (offset is into the region, file
 *                                its start), `?` a process that is gone
 *
 * The first line of page 0 is "samples N lost M". */
#ifndef MINIKERN_KERNEL_PCSAMPLE_H
#define MINIKERN_KERNEL_PCSAMPLE_H

#include <stdbool.h>
#include <stdint.h>

/* One sample, from the trap's entry: no lock is held and none is taken. */
void pcsample_take(uint64_t pc, bool from_user);

uint32_t pcsample_file(char *out, uint32_t room);
int32_t pcsample_write(const char *text, uint32_t n);

#endif
