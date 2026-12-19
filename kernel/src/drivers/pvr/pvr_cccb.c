/* pvr_cccb — see pvr_cccb.h. */
#include "drivers/pvr/pvr_cccb.h"

#define HEADER ((uint32_t)sizeof(struct rogue_fwif_ccb_cmd_header))

void pvr_cccb_init(struct pvr_cccb *r, void *ctl, void *ring, uint32_t bytes) {
    *r = (struct pvr_cccb){.ctl = ctl, .ring = ring, .bytes = bytes};
    r->ctl->write_offset = 0;
    r->ctl->read_offset = 0;
    r->ctl->dep_offset = 0;
    r->ctl->wrap_mask = bytes - 1u;
}

uint32_t pvr_cccb_command(uint32_t bytes) {
    return HEADER + ((bytes + 7u) & ~7u);
}

/* Half of it: the other half may have to be padded over. */
bool pvr_cccb_can_fit(const struct pvr_cccb *r, uint32_t bytes) {
    return bytes <= r->bytes / 2u - HEADER;
}

static uint32_t room(const struct pvr_cccb *r) {
    return (r->ctl->read_offset - r->write - 1u) & (r->bytes - 1u);
}

/* With what is padded over when they do not fit before the end, where a
 * padding command must always fit too. */
bool pvr_cccb_fits(const struct pvr_cccb *r, uint32_t bytes) {
    uint32_t to_the_end = r->bytes - r->write;
    return room(r) >= bytes + (bytes + HEADER > to_the_end ? to_the_end : 0);
}

/* In 32-bit words, with zeroes after the last byte. */
static void copy(const struct pvr_cccb *r, uint32_t at, const void *from, uint32_t bytes) {
    const uint8_t *p = from;
    for (uint32_t i = 0; i < ((bytes + 7u) & ~7u); i += 4u) {
        uint32_t word = 0;
        for (uint32_t b = 0; b < 4u && i + b < bytes; b++) {
            word |= (uint32_t)p[i + b] << (8u * b);
        }
        *(volatile uint32_t *)(r->ring + at + i) = word;
    }
}

void pvr_cccb_put(struct pvr_cccb *r, uint32_t type, const void *data, uint32_t bytes, uint32_t job) {
    uint32_t whole = pvr_cccb_command(bytes), to_the_end = r->bytes - r->write;
    struct rogue_fwif_ccb_cmd_header h = {
        .cmd_type = type, .cmd_size = whole - HEADER, .ext_job_ref = job, .int_job_ref = job};
    if (whole + HEADER > to_the_end) {
        const struct rogue_fwif_ccb_cmd_header pad = {.cmd_type = ROGUE_FWIF_CCB_CMD_TYPE_PADDING,
                                                      .cmd_size = to_the_end - HEADER};
        copy(r, r->write, &pad, HEADER);
        r->write = 0;
    }
    copy(r, r->write, &h, HEADER);
    copy(r, r->write + HEADER, data, bytes);
    r->write += whole;
}
