/* nvme — the M.2 slot: a solid-state drive, as a `struct blockdev`.
 *
 * This is the storage the VisionFive 2 is worth using, and the driver is
 * short because NVMe is a sane interface: a controller with a pair of
 * **queues in host memory**, a doorbell register per queue, and commands
 * that are 64-byte structures. There is no bus protocol to implement, no
 * command set to negotiate, and no vendor variation to accommodate — the
 * specification is the whole contract.
 *
 * The shape:
 *
 *   * an **admin queue** pair, created before the controller is enabled,
 *     which is how the driver asks what the drive is and creates the queues
 *     it will actually use;
 *   * one **I/O queue** pair for reads and writes;
 *   * a doorbell per queue, written to say "there is a new entry", and a
 *     phase bit in each completion that flips every time the ring wraps —
 *     which is how a driver knows an entry is new without the controller
 *     having to clear anything.
 *
 * The phase bit is the part worth reading carefully: completions are not
 * zeroed between passes, so "is this entry new?" is answered by comparing
 * its phase with the one the driver expects, and that expectation inverts
 * each time the ring wraps. A driver that forgets to invert it hangs on the
 * 33rd command — long after any quick test would have passed.
 */
#ifndef MINIKERN_DRIVERS_NVME_H
#define MINIKERN_DRIVERS_NVME_H

#include "core/blockdev.h"
#include "core/fdt.h"

/* The PCI class of an NVMe controller: mass storage, non-volatile memory,
 * NVM Express. */
#define NVME_PCI_CLASS 0x010802u
#define NVME_PCI_CLASS_MASK 0xffffffu  /* exact: NVM Express is one thing */

/* Finds an NVMe controller behind the PCIe bus, brings it up, identifies
 * namespace 1 and presents it as a block device.
 *
 * KERR_NOENT when there is no such controller — the ordinary case on a board
 * with an empty M.2 slot. KERR_TIMEDOUT when the controller never becomes
 * ready, which is a real outcome and is reported rather than waited on for
 * ever. */
int nvme_init(struct blockdev *out);

/* The controller disabled and its interrupts masked: it fetches no queue and
 * writes no memory until started again. What a booting kernel does before it
 * hands the machine to a restored one (hibernation), whose queues are
 * elsewhere: nothing must be left that could read stale ones. */
void nvme_quiesce(void);

/* The controller started again over the queues it already has: what a
 * restored kernel does (hibernation), whose controller the boot before it
 * reset and then disabled. The drive's geometry and identity are kept. */
int nvme_restart(void);

/* Moves completions from spinning to sleeping, once there is an interrupt
 * controller to deliver through. Safe to call when there is no NVMe device
 * and safe to skip entirely: the driver polls correctly either way, and must,
 * because it is used before this can be called. */
int nvme_use_interrupts(const struct fdt *fdt);

/* Reports what the device tree says about the drive's interrupt and arms
 * nothing. For reading a source number without risking the storm that
 * enabling the wrong one causes. */
void nvme_irq_probe_only(bool on);

/* Reports which word of the PCIe bridge's control window a real completion
 * moves, and which bit — the measurement the interrupt path's one remaining
 * assumption needs. Enables nothing at the interrupt controller. */
void nvme_measure_intx(const struct fdt *fdt, uint32_t mask, uint32_t source);

/* Waits that timed out rather than being woken — the number that says
 * whether arming actually helped. */
uint64_t nvme_interrupts_missed_count(void);

/* Flush commands sent (0 on a drive without a volatile write cache, where a
 * flush has nothing to do), and completions found at the queue head that
 * named another command — which serialisation keeps at 0 (nvme_io.h). */
uint64_t nvme_flush_count(void);
uint64_t nvme_completion_mismatches_count(void);

/* What it found, for the boot log: the model as the drive reports it, and
 * its geometry. */
const char *nvme_model(void);
uint64_t nvme_blocks(void);
uint32_t nvme_block_size(void);

/* The drive's temperatures now, in millidegrees Celsius, read with the
 * standard SMART / Health log page: `mdeg[0]` the composite one, `mdeg[n]`
 * its sensor n, `INT32_MIN` for one it does not report. How many are there;
 * 0 when there is no drive or it did not answer. **The caller may be made to
 * wait** (the command is one of the drive's, behind the I/O path's lock, and
 * its wait lets the kernel lock go), so this is asked seldom and never from
 * an interrupt. A read: nothing on the drive changes. */
uint32_t nvme_temperatures(int32_t mdeg[9]);

/* Whether the drive takes deallocate (TRIM), from Identify Controller's
 * ONCS, and whether a deallocated block then reads as zeroes (DLFEAT). */
bool nvme_can_deallocate(void);
bool nvme_deallocated_reads_zero(void);

#endif
