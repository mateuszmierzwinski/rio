/* kdl_cmds — what the kernel debugger can show (plan K3.5, K3.6).
 *
 *   threads, thread <tid>    every thread; one, with its user registers
 *   procs                    every process
 *   dmesg [lines]            the end of the kernel's log
 *   irqs, timers             interrupt handlers and their counts; what is due
 *   mem <addr> <len>         memory, physical or the kernel's virtual
 *   r <addr> [1|2|4|8]       one register, by physical address
 *   w ! <addr> <value> [..]  writes one; the lone `!` is the guard
 *
 * One record a line, `key=value`, for a host tool to read. Nothing here
 * allocates, takes a lock or sleeps. **An address is looked up before it is
 * touched**, so a wrong one is an answer and not a fault inside the debugger. */
#ifndef MINIKERN_KERNEL_KDL_CMDS_H
#define MINIKERN_KERNEL_KDL_CMDS_H

/* Registers them all. After `kdl_init`. */
void kdl_cmds_install(void);

#endif
