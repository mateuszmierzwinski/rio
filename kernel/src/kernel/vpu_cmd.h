/* vpu_cmd — how the video unit's firmware is spoken to: its registers by what
 * they are for, and the three moves every command is made of (issue, wait
 * until it is not busy, ask whether it was taken). The numbers are the
 * hardware's (read from Linux's and StarFive's `wave5`); the code is ours. */
#ifndef MINIKERN_KERNEL_VPU_CMD_H
#define MINIKERN_KERNEL_VPU_CMD_H

#include <stdint.h>

/* Registers, byte offsets. Those from 0x100 are a command's arguments and
 * answers: the same offset means different things to different commands. */
enum {
    R_POWER_CONF = 0x0000,
    R_FIO_CTRL = 0x0020, /* the indirect registers: address and go */
    R_FIO_DATA = 0x0024,
    R_VINT_REASON_CLR = 0x0034,
    R_HOST_INT_REQ = 0x0038,
    R_VINT_CLEAR = 0x003c,
    R_INT_STATUS = 0x0044,
    R_VINT_ENABLE = 0x0048,
    R_VINT_REASON = 0x004c,
    R_REMAP_CTRL = 0x0060,
    R_REMAP_VADDR = 0x0064,
    R_REMAP_PADDR = 0x0068,
    R_REMAP_CORE_START = 0x006c,
    R_BUSY = 0x0070,
    R_CONFIG0 = 0x0098,
    R_COMMAND = 0x0100,
    R_QUERY_OPTION = 0x0104, /* and a command's option */
    R_RET_SUCCESS = 0x0108,
    R_RET_FAIL_REASON = 0x010c,
    R_INSTANCE_INFO = 0x0110,
    R_COMMAND_END = 0x0200,
    R_RET_QUEUE_STATUS = 0x01e0,
    R_RET_PICTURES_DONE = 0x01e8, /* a bit an instance whose picture command ended */
    R_RET_SEQ_DONE = 0x01fc,      /* a bit an instance whose stream header was read */
    /* the firmware's start */
    R_CODE_BASE = 0x0110,
    R_CODE_SIZE = 0x0114,
    R_CODE_PARAM = 0x0118,
    R_TEMP_BASE = 0x011c,
    R_TEMP_SIZE = 0x0120,
    R_HW_OPTION = 0x012c,
    R_SEC_AXI_PARAM = 0x0180,
    /* answers to "who are you" */
    R_RET_FW_VERSION = 0x0118,
    R_RET_PRODUCT_NAME = 0x011c,
    R_RET_PRODUCT_VERSION = 0x0120,
    R_RET_STD_DEF0 = 0x0124,
    R_RET_STD_DEF1 = 0x0128,
    R_RET_FEATURES = 0x012c,
    R_RET_CUSTOMER = 0x0140,
    /* indirect */
    F_BACKBONE_AXI_ID = 0xfe0c,
    F_BACKBONE_EXT_ADDR = 0xfec0,
    F_BACKBONE_AXI_PARAM = 0xfee0,
};

#define FIO_WRITE (1u << 16)
#define FIO_READY (1u << 31)
#define CONFIG0_BACKBONE (1u << 16)

/* Commands. */
#define COMMAND_INIT 0x0001u
#define COMMAND_CREATE 0x0008u
#define COMMAND_FLUSH 0x0010u
#define COMMAND_DESTROY 0x0020u
#define COMMAND_READ_HEADER 0x0040u
#define COMMAND_SET_FRAMES 0x0080u
#define COMMAND_PICTURE 0x0100u
#define COMMAND_QUERY 0x4000u
#define COMMAND_MORE_STREAM 0x8000u

/* What a query asks. */
#define QUERY_WHO 0u
#define QUERY_RESULT 2u
#define QUERY_SHOWN 3u /* frames given back, or kept */
#define QUERY_READ_POINTER 5u

/* Why the unit interrupts (bits of R_VINT_REASON). */
#define VPU_INT_SEQ (1u << 6)
#define VPU_INT_PICTURE (1u << 8)
#define VPU_INT_STREAM_EMPTY (1u << 15)

/* An instance for a command: its number and what it decodes. */
#define VPU_CODEC_HEVC 0u
#define VPU_CODEC_AVC 2u
#define VPU_NO_INSTANCE UINT32_MAX
static inline uint32_t vpu_instance(uint32_t id, uint32_t codec) {
    return (codec << 16) | (id & 0xffffu);
}

uint32_t vpu_rd(uint32_t offset);
void vpu_wr(uint32_t offset, uint32_t value);

/* Sleeps a millisecond at a time until the register reads `want` under
 * `mask`; KERR_TIMEDOUT after `limit_ns`. The kernel lock is not held for it. */
int vpu_wait(uint32_t offset, uint32_t mask, uint32_t want, uint64_t limit_ns);

/* Until the unit is not busy (ten seconds at most, as Linux allows). */
int vpu_wait_idle(void);

/* Issues `command` for `instance` (VPU_NO_INSTANCE: for the unit) and waits
 * until the unit is not busy. Its arguments are written before. */
int vpu_command(uint32_t instance, uint32_t command);

/* A query: the same, with what is asked. */
int vpu_query(uint32_t instance, uint32_t what);

/* KERR_OK when the unit took the last command; KERR_IO with its reason in
 * `*fail` when it did not. */
int vpu_cmd_taken(uint32_t *fail);

/* Waits for one of `reasons` to be raised, acknowledges all that are, and
 * says which were. KERR_TIMEDOUT after `limit_ns`. */
int vpu_wait_reason(uint32_t reasons, uint64_t limit_ns, uint32_t *raised);

#endif
