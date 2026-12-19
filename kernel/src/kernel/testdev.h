/* testdev — a device that exists to be tested (plan C0.1).
 *
 * `/dev/rio-test`, with `minikern.testdev` on the command line and not
 * otherwise. It does what a GPU driver's node does, with nothing behind it:
 * each open is its own mailbox of 64 bytes with a page of its own to map, and
 * one page is shared by all. tests/userland/chardev drives it. */
#ifndef MINIKERN_KERNEL_TESTDEV_H
#define MINIKERN_KERNEL_TESTDEV_H

int testdev_install(void);

#endif
