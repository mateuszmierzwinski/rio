/* usbdisk — USB mass-storage devices as disks (plan K10.1).
 *
 * Each enumerated device with a storage interface that speaks SCSI over the
 * Bulk-Only Transport gets its two bulk endpoints, is configured, asked who
 * it is and how big, and waited for until it is ready. Its blocks are then
 * read and written (core/usbstor.h for the bytes, drivers/xhci.h for the
 * transfers).
 *
 * **Several at once** (a stick and a drive in an adapter: Matt's bench,
 * 2026-12-29): up to USBDISK_MAX, each with a number it keeps from when it
 * comes until it goes. One command at a time over all of them: the turn is
 * the driver's, not a disk's. `/proc/usbdisk` says what is there and how it
 * has gone. */
#ifndef MINIKERN_KERNEL_USBDISK_H
#define MINIKERN_KERNEL_USBDISK_H

#include <stdbool.h>
#include <stdint.h>

#define USBDISK_MAX 4u

/* Every storage device among those enumerated, brought up: how many are. */
int usbdisk_install(void);

/* After the controller was started again (a restored kernel): each disk that
 * was up has its pipes opened anew. A bit for each number whose disk is not
 * there any more, or has another in its place (taken as another when its
 * size differs): it is down, as one pulled out. */
uint32_t usbdisk_restart(void);

/* A device (at boot, or one that came after: xhci_rescan) brought up when it
 * is a storage device: its disk number. KERR_NOENT for another kind of
 * device, KERR_NOENT too when it is a disk already,
 * KERR_BUSY when it is one and every number is taken, the
 * error when it would not come up. */
int usbdisk_attach(uint32_t device);

/* Device `device` was pulled out: the number of the disk it was, down from
 * now (every read and write answers KERR_NODEV), or KERR_NOENT. */
int usbdisk_gone(uint32_t device);

bool usbdisk_present(uint32_t disk);
uint64_t usbdisk_blocks(uint32_t disk);
uint32_t usbdisk_block_bytes(uint32_t disk);

/* `count` blocks from `lba`, into or out of `buf`. KERR_INVAL past the end,
 * KERR_NODEV without that disk, KERR_IO when the device failed the command. */
int usbdisk_read(uint32_t disk, uint64_t lba, uint32_t count, void *buf);
int usbdisk_write(uint32_t disk, uint64_t lba, uint32_t count, const void *buf);
int usbdisk_flush(uint32_t disk);

/* While `kept`, number `n` is given to no disk that comes: the one that
 * had it was pulled out with files open, and what is still mounted from it
 * would read the newcomer's blocks. */
void usbdisk_keep_number(uint32_t n, bool kept);

/* The maker and product of the disk that has number `n`, or had it last, as
 * one text ("Memorex USB Flash Drive"); "" when it never had one. */
const char *usbdisk_model(uint32_t disk);

/* `/proc/usbdisk`. */
uint32_t usbdisk_text(char *out, uint32_t room);

#endif
