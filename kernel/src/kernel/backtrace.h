/* backtrace — the calls that led to a place in the kernel, by name (K3.7).
 *
 *   bt              this hart: the break-in, the driver or the panic
 *   bt <tid>        a thread, wherever it is in the kernel
 *   bt hart <n>     another hart, parked
 *
 * One record a call, innermost first: `bt n=2 pc=0x… at=xfs_read+0x1c`. The
 * walk crosses traps, and a user program ends it. */
#ifndef MINIKERN_KERNEL_BACKTRACE_H
#define MINIKERN_KERNEL_BACKTRACE_H

#include <stdint.h>

struct trapframe;

/* Registers `bt`, and checks the symbol table against this image. */
void backtrace_install(void);

/* Prints the calls a thread is in, for the debugger; 0, or 1 and why not. */
int backtrace_of_thread(uint64_t tid);

/* Prints the calls that led to a fault. A fault of its own ends it. */
void backtrace_of_panic(const struct trapframe *tf);

#endif
