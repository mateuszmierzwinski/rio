/* usbdisk — a USB mass-storage device as a disk (plan K10.1).
 *
 * After xHCI has enumerated what is plugged in: the first device with a
 * storage interface that speaks SCSI over the Bulk-Only Transport gets its
 * two bulk endpoints, is configured, asked who it is and how big, and waited
 * for until it is ready. Its blocks are then read and written a page at a
 * time (core/usbstor.h for the bytes, drivers/xhci.h for the transfers).
 *
 * **Found at boot only, and not yet a volume**: hot-plug and the disk layer's
 * second disk are the steps after this one. `/proc/usbdisk` says what was
 * found and how it has gone. */
#ifndef MINIKERN_KERNEL_USBDISK_H
#define MINIKERN_KERNEL_USBDISK_H

#include <stdbool.h>
#include <stdint.h>

/* Looks for a storage device among those enumerated and brings it up.
 * KERR_NOENT when there is none, another error when one would not come up. */
int usbdisk_install(void);

/* After the controller was started again (a restored kernel): the disk that
 * was up is found among the devices and its pipes opened anew. False when
 * it is not there any more, or another is in its place (taken as another
 * when its size differs): it is down, as one pulled out. True when none
 * was up. */
bool usbdisk_restart(void);

/* A device that came after the boot (xhci_rescan): brought up when it is a
 * storage device and no disk is up. KERR_NOENT for another kind of device,
 * KERR_BUSY when a disk is up already (one at a time), the error when it
 * would not come up. */
int usbdisk_attach(uint32_t device);

/* Device `device` was pulled out. True when it was the disk: it is down
 * from now, and every read and write answers KERR_NODEV. */
bool usbdisk_gone(uint32_t device);

bool usbdisk_present(void);
uint64_t usbdisk_blocks(void);
uint32_t usbdisk_block_bytes(void);

/* `count` blocks from `lba`, into or out of `buf`. KERR_INVAL past the end,
 * KERR_NODEV without a disk, KERR_IO when the device failed the command. */
int usbdisk_read(uint64_t lba, uint32_t count, void *buf);
int usbdisk_write(uint64_t lba, uint32_t count, const void *buf);
int usbdisk_flush(void);

/* The disk's maker and product as one text ("Memorex USB Flash Drive"), "" when there is none. */
const char *usbdisk_model(void);

/* `/proc/usbdisk`. */
uint32_t usbdisk_text(char *out, uint32_t room);

#endif
