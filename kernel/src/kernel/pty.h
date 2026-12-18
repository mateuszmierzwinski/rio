/* Pseudo-terminals: `/dev/ptmx` and `/dev/pts/N`, as on Linux.
 *
 * A pair of ends around one line discipline (`core/tty.c`, the same one the
 * console runs). What is written to the **master** is typed at the
 * terminal: it is edited, echoed and turned into signals as keys would be.
 * What a program writes to the **slave** is the terminal's output, which
 * the master reads. An SSH server holds the master and gives the slave to
 * the login shell, which is what lets the shell edit its own line (TAB
 * completion needs every key, not a finished line) and lets ^C interrupt a
 * command rather than end the session.
 *
 * A slave becomes a session's **controlling terminal** with `TIOCSCTTY`;
 * `/dev/tty` then opens it, ^C and ^Z go to its foreground process group,
 * and closing the master hangs the session up (`SIGHUP`, then end of file).
 *
 * Every entry point runs under the kernel lock, as the rest of the file
 * layer does.
 */
#ifndef MINIKERN_KERNEL_PTY_H
#define MINIKERN_KERNEL_PTY_H

#include <stdbool.h>
#include <stdint.h>

/* How many pairs may exist at once. */
#define PTY_MAX 16u

/* `open("/dev/ptmx")`: a new pair, its master installed as a descriptor.
 * The slave starts locked, as Linux's does, until `TIOCSPTLCK` 0. */
int pty_open_master(uint32_t flags);

/* Whether a path names a slave, `/dev/pts/<n>`. */
bool pty_is_slave_path(const char *path);

/* `open("/dev/pts/<n>")`: the slave of an unlocked pair whose master is
 * open, for root or the uid that opened the master. */
int pty_open_slave_path(const char *path, uint32_t flags);

/* `open("/dev/tty")` for a process whose session has a pseudo-terminal as
 * its controlling terminal; `KERR_NXIO` when it has none. */
int pty_open_controlling(uint32_t flags);

#endif
