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

bool usbdisk_present(void);
uint64_t usbdisk_blocks(void);
uint32_t usbdisk_block_bytes(void);

/* `count` blocks from `lba`, into or out of `buf`. KERR_INVAL past the end,
 * KERR_NODEV without a disk, KERR_IO when the device failed the command. */
int usbdisk_read(uint64_t lba, uint32_t count, void *buf);
int usbdisk_write(uint64_t lba, uint32_t count, const void *buf);
int usbdisk_flush(void);

/* `/proc/usbdisk`. */
uint32_t usbdisk_text(char *out, uint32_t room);

#endif
