#include "drivers/nvme_io.h"

#include <stddef.h>

#include "core/errno.h"

/* **A PRP entry addresses from its offset to the end of its page, and no
 * further.** A page-aligned buffer hides that completely; a heap buffer
 * eight bytes into a page does not — the first entry covers 4088 bytes and
 * the last eight go nowhere (byte 4088 of a block once read back as zero).
 * So `prp2` is set whenever the transfer runs past `prp1`'s page: the next
 * page for exactly two, the list page (one 4 KiB page of addresses: 2 MiB)
 * for more. The list is read by the controller during the transfer, which
 * is why only the lock's holder may write it. */
uint64_t nvme_describe_buffer(uint64_t at, uint64_t bytes, uint64_t *list, uint64_t list_bus) {
    uint64_t first_page_has = NVME_PAGE_BYTES - (at & (NVME_PAGE_BYTES - 1u));
    uint64_t next = (at & ~(uint64_t)(NVME_PAGE_BYTES - 1u)) + NVME_PAGE_BYTES;
    uint64_t pages;
    if (bytes <= first_page_has) {
        return 0; /* it all fits in the first page */
    }
    pages = (bytes - first_page_has + NVME_PAGE_BYTES - 1u) / NVME_PAGE_BYTES;
    if (pages == 1u) {
        return next;
    }
    for (uint64_t i = 0; i < pages && i < NVME_PRP_ENTRIES; i++) {
        list[i] = next + i * NVME_PAGE_BYTES;
    }
    return list_bus;
}

/* One read or write command, the lock already held. */
static int transfer_one(struct nvme_io *io, uint8_t opcode, uint64_t lba, uint32_t blocks,
                        void *buf) {
    struct nvme_command cmd = {0};
    uint64_t at = io->queue.bus(io->queue.self, buf);
    uint64_t bytes = (uint64_t)blocks * io->block_size;
    if (bytes > io->max_transfer) {
        return KERR_INVAL; /* the caller splits it: MDTS, or one list page */
    }
    cmd.opcode = opcode;
    cmd.namespace_id = 1;
    cmd.prp1 = at;
    cmd.prp2 = nvme_describe_buffer(at, bytes, io->prp_list,
                                    io->queue.bus(io->queue.self, io->prp_list));
    cmd.cdw10 = (uint32_t)lba;
    cmd.cdw11 = (uint32_t)(lba >> 32);
    cmd.cdw12 = blocks - 1u; /* zero-based, as the specification has it */
    return io->queue.submit(io->queue.self, &cmd);
}

/* Splits a request into commands the list can describe, the lock held. */
static int transfer_all(struct nvme_io *io, uint8_t opcode, uint64_t lba, uint32_t blocks,
                        void *buf) {
    uint32_t per = (uint32_t)(io->max_transfer / io->block_size);
    uint8_t *to = buf;
    if (per == 0) {
        return KERR_INVAL;
    }
    while (blocks > 0) {
        uint32_t n = blocks < per ? blocks : per;
        int rc = transfer_one(io, opcode, lba, n, to);
        if (rc != KERR_OK) {
            return rc;
        }
        lba += n;
        blocks -= n;
        to += (size_t)n * io->block_size;
    }
    return KERR_OK;
}

int nvme_io_transfer(struct nvme_io *io, uint8_t opcode, uint64_t lba, uint32_t blocks,
                     void *buf) {
    int rc;
    exclusion_take(&io->lock);
    rc = transfer_all(io, opcode, lba, blocks, buf);
    exclusion_give(&io->lock);
    return rc;
}

int nvme_io_flush(struct nvme_io *io) {
    struct nvme_command cmd = {0};
    int rc;
    if (!io->volatile_cache) {
        return KERR_OK; /* no volatile cache: a completed write is already durable */
    }
    cmd.opcode = NVME_IO_FLUSH;
    cmd.namespace_id = 1;
    exclusion_take(&io->lock);
    rc = io->queue.submit(io->queue.self, &cmd);
    io->flushes++;
    exclusion_give(&io->lock);
    return rc;
}

int nvme_io_deallocate(struct nvme_io *io, uint64_t lba, uint32_t blocks) {
    struct nvme_command cmd = {0};
    int rc;
    exclusion_take(&io->lock);
    io->ranges[0] = (struct nvme_dsm_range){.attributes = 0, .blocks = blocks, .lba = lba};
    cmd.opcode = NVME_IO_DSM;
    cmd.namespace_id = 1;
    cmd.prp1 = io->queue.bus(io->queue.self, io->ranges);
    cmd.cdw10 = 0; /* one range, zero-based */
    cmd.cdw11 = NVME_DSM_DEALLOCATE;
    rc = io->queue.submit(io->queue.self, &cmd);
    exclusion_give(&io->lock);
    return rc;
}

/* A sixteen-bit kelvin reading as millidegrees Celsius, or INT32_MIN. */
static int32_t kelvin_to_mdeg(uint32_t kelvin) {
    int32_t mdeg = (int32_t)kelvin * 1000 - 273150;
    return kelvin == 0 || mdeg < -60000 || mdeg > 150000 ? INT32_MIN : mdeg;
}

uint32_t nvme_health_temperatures(const uint8_t *page, int32_t mdeg[NVME_TEMPERATURES]) {
    uint32_t there = 0;
    mdeg[0] = kelvin_to_mdeg((uint32_t)page[1] | ((uint32_t)page[2] << 8));
    for (uint32_t i = 0; i < NVME_HEALTH_SENSORS; i++) {
        const uint8_t *at = page + 200u + 2u * i;
        mdeg[1u + i] = kelvin_to_mdeg((uint32_t)at[0] | ((uint32_t)at[1] << 8));
    }
    for (uint32_t i = 0; i < NVME_TEMPERATURES; i++) {
        there += mdeg[i] != INT32_MIN ? 1u : 0u;
    }
    return there;
}

bool nvme_identify_volatile_cache(const uint8_t *controller_page) {
    return (controller_page[NVME_IDENTIFY_VWC] & 1u) != 0;
}

enum nvme_completion_state nvme_completion_state(const volatile struct nvme_completion *c,
                                                 bool phase, uint16_t id) {
    /* A completion is new when its phase matches what this pass expects:
     * the entries are never cleared, so this bit alone separates a fresh
     * completion from last pass's. */
    if (((c->status & 1u) != 0) != phase) {
        return NVME_CQ_EMPTY;
    }
    return c->command_id == id ? NVME_CQ_OURS : NVME_CQ_FOREIGN;
}
