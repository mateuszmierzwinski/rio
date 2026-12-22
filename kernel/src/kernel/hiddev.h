/* hiddev — USB keyboards and mice, in the boot protocol, as /dev/hid (plan
 * E4.5).
 *
 * At boot, after xHCI has enumerated what is on its root ports: each device's
 * configuration descriptor is read (core/usbdesc.h), its boot keyboard and
 * mouse interfaces get their interrupt IN endpoints configured, the device is
 * configured, and each interface is put in the boot protocol (a device starts
 * in the report protocol, HID 1.11 7.2.6) — a keyboard also told to report
 * only on change (SET_IDLE 0). Then a kernel thread, `usbhid`, takes the
 * controller's events every 8 ms, the period a boot keyboard or mouse reports
 * at, and makes each report into records (core/hidinput.h).
 *
 * **Polled, not interrupt-driven**, on purpose for now: the VL805's interrupt
 * reaches the PLIC through the PCIe bridge's INTx, which no driver here takes
 * yet but NVMe's, on the other controller. 125 looks a second at one cache
 * line each, only while a HID device is there.
 *
 * /dev/hid is read by one holder at a time (displayd): whole 32-byte records,
 * KERR_AGAIN when there are none (the read path sleeps on it, poll says
 * EPOLLIN). With `minikern.hidlog` and no holder, the thread prints each
 * record instead: what the QEMU test and a first look at the board read.
 *
 * Not yet: devices behind a hub (the board's VL805 has one: a keyboard there
 * needs the hub's ports, a route string and a transaction translator),
 * hot-plug, and an endpoint stopped by an error is left stopped. */
#ifndef MINIKERN_KERNEL_HIDDEV_H
#define MINIKERN_KERNEL_HIDDEV_H

#include <stdbool.h>

#include "kernel/synthfs.h"

#define HIDDEV_PATH "/dev/hid"

/* Finds and starts the boot keyboards and mice, registers /dev/hid with
 * `owner` and starts the thread. KERR_NOENT when there is none (nothing is
 * registered or started then). */
int hiddev_install(const struct device_owner *owner, bool log_records);

#endif
