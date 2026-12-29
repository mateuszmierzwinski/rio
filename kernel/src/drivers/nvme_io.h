/* nvme_io — the NVMe I/O command path, without the controller.
 *
 * What a read, a write, a deallocate or a flush puts in a submission entry,
 * how a buffer is described to the controller (PRP entries and the list
 * page), and **who may be building one at a time**. The queue itself —
 * doorbells, the completion ring, the interrupt wait — is behind
 * `nvme_queue_port`, so this is pure and host-tested (`nvme_io_test`).
 *
 * **One command in flight, enforced, not assumed.** The queue's wait for a
 * completion lets the kernel lock go (`irqwait_wait`), so a second thread
 * can enter the driver while the first command's transfer runs. There is
 * one PRP list page and one range page, and the controller reads them
 * during the transfer: a second command built meanwhile rewrote the list
 * the first was still being served from, and the first command wrote the
 * second's pages at its own blocks. And the queue takes the completion at
 * its head as its own, which with two in flight hands one waiter the
 * other's. So `lock` is held from building a command until its completion
 * has been consumed. Serialising was chosen over per-command lists and
 * command-id matching: the transfer, not the submission, is the cost (one
 * PCIe gen2 x1 link, 337 MB/s at queue depth one), and a single holder keeps
 * the queue's "my completion is at the head" true by construction. */
#ifndef MINIKERN_DRIVERS_NVME_IO_H
#define MINIKERN_DRIVERS_NVME_IO_H

#include <stdbool.h>
#include <stdint.h>

#include "core/ports.h"

/* I/O command opcodes (NVM command set). */
#define NVME_IO_FLUSH 0x00u
#define NVME_IO_WRITE 0x01u
#define NVME_IO_READ 0x02u
#define NVME_IO_DSM 0x09u     /* Dataset Management: here, deallocate */
#define NVME_DSM_DEALLOCATE 4u /* cdw11 bit 2, "AD" */

/* Identify Controller byte 525, VWC: bit 0 says a volatile write cache is
 * present, so a written block is durable only after a Flush. */
#define NVME_IDENTIFY_VWC 525u

/* The page size the controller is configured for (CC.MPS 0 = 4 KiB); a PRP
 * entry addresses within one of these. One list page names this many. */
#define NVME_PAGE_BYTES 4096u
#define NVME_PRP_ENTRIES (NVME_PAGE_BYTES / 8u)

/* A 64-byte submission entry, as the specification lays it out. Only the
 * fields this driver sets are named; the rest must be zero, which is why
 * every command starts from a cleared structure. */
struct nvme_command {
    uint8_t opcode;
    uint8_t flags;
    uint16_t command_id;
    uint32_t namespace_id;
    uint64_t reserved;
    uint64_t metadata;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
};

struct nvme_completion {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t command_id;
    uint16_t status; /* bit 0 is the phase; the rest is the status code */
};

/* One Dataset Management range, as the controller reads it. */
struct nvme_dsm_range {
    uint32_t attributes;
    uint32_t blocks;
    uint64_t lba;
};

/* The I/O queue: `submit` puts one command on it, waits for its completion
 * (possibly releasing the kernel lock) and consumes it, returning KERR_OK or
 * an error; `bus` is the address the controller uses for kernel memory. */
struct nvme_queue_port {
    int (*submit)(void *self, const struct nvme_command *cmd);
    uint64_t (*bus)(void *self, const void *kernel_address);
    void *self;
};

/* The command path's state. **`lock` protects `prp_list`, `ranges`, the
 * queue behind `queue` and `flushes`**: taken by every public operation
 * below from building its first command until its last completion is
 * consumed. The other fields are set once at bring-up. */
struct nvme_io {
    struct nvme_queue_port queue;
    struct exclusion_port lock;
    uint64_t *prp_list;            /* one page, page-aligned */
    struct nvme_dsm_range *ranges; /* one page, page-aligned */
    uint32_t block_size;
    uint64_t max_transfer; /* bytes one command may move: MDTS, or one list page */
    bool volatile_cache;   /* Identify's VWC: a Flush is needed for durability */
    uint64_t flushes;      /* Flush commands sent */
};

/* What `prp2` must be for a transfer of `bytes` at bus address `at`: 0 when
 * it fits the first page, the next page's address when it needs exactly
 * two, else `list_bus` — after filling `list` (NVME_PRP_ENTRIES long) with
 * the pages after the first. */
uint64_t nvme_describe_buffer(uint64_t at, uint64_t bytes, uint64_t *list, uint64_t list_bus);

/* Reads or writes `blocks` blocks at `lba` (opcode NVME_IO_READ/WRITE),
 * split into commands of at most `max_transfer` bytes, all under one hold
 * of the lock. The first error ends it. */
int nvme_io_transfer(struct nvme_io *io, uint8_t opcode, uint64_t lba, uint32_t blocks,
                     void *buf);

/* Makes every completed write durable: a Flush (namespace 1) when the drive
 * has a volatile write cache, nothing when it has not — its writes are
 * durable when they complete, and a Flush would be a no-op round trip. */
int nvme_io_flush(struct nvme_io *io);

/* Deallocates (TRIMs) one range. */
int nvme_io_deallocate(struct nvme_io *io, uint64_t lba, uint32_t blocks);

/* The SMART / Health Information log page (log identifier 02h) is 512
 * bytes; the temperatures in it are sixteen-bit kelvins: the composite one
 * at byte 1, then up to eight sensors from byte 200, zero for one the drive
 * does not have. */
#define NVME_HEALTH_BYTES 512u
#define NVME_HEALTH_SENSORS 8u
#define NVME_TEMPERATURES (1u + NVME_HEALTH_SENSORS)

/* The temperatures of a health page in millidegrees Celsius: `mdeg[0]` the
 * composite one, `mdeg[n]` sensor n, `INT32_MIN` for one the drive does not
 * report or whose value no drive can be at (below -60 or above 150 degrees).
 * How many of the nine are there. */
uint32_t nvme_health_temperatures(const uint8_t *page, int32_t mdeg[NVME_TEMPERATURES]);

/* Whether Identify Controller says a volatile write cache is present. */
bool nvme_identify_volatile_cache(const uint8_t *controller_page);

/* What the completion-queue entry at the head says about command `id`:
 * nothing new yet (its phase is last pass's), its completion, or **another
 * command's** — which, with one in flight, means the queue state is not
 * what the waiter believes, and the waiter must not take it as its own. */
enum nvme_completion_state {
    NVME_CQ_EMPTY,
    NVME_CQ_OURS,
    NVME_CQ_FOREIGN,
};
enum nvme_completion_state nvme_completion_state(const volatile struct nvme_completion *c,
                                                 bool phase, uint16_t id);

#endif /* MINIKERN_DRIVERS_NVME_IO_H */
