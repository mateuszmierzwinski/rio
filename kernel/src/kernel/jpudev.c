#include "kernel/jpudev.h"

#include <stddef.h>
#include "core/bytes.h"

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/area.h"
#include "core/errno.h"
#include "core/jpuplan.h"
#include "drivers/jpu_jh7110.h"
#include "kernel/dmamem.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"

/* The unit's registers that a decode touches (bank 0). */
#define PIC_START 0x000u
#define PIC_STATUS 0x004u
#define PIC_ERRMB 0x008u
#define PIC_SETMB 0x00cu
#define PIC_CTRL 0x010u
#define PIC_SIZE 0x014u
#define MCU_INFO 0x018u
#define ROT_INFO 0x01cu
#define SCL_INFO 0x020u
#define CLP_INFO 0x028u
#define OP_INFO 0x02cu
#define DPB_CONFIG 0x030u
#define DPB_BASE_Y 0x034u
#define DPB_BASE_C 0x038u
#define DPB_BASE_C2 0x03cu
#define DPB_YSTRIDE 0x064u
#define DPB_CSTRIDE 0x068u
#define HUFF_CTRL 0x080u
#define HUFF_ADDR 0x084u
#define HUFF_DATA 0x088u
#define QMAT_CTRL 0x090u
#define QMAT_DATA 0x098u
#define RST_INTVAL 0x0b0u
#define RST_INDEX 0x0b4u
#define RST_COUNT 0x0b8u
#define INTR_MASK 0x0c0u
#define DPCM_DIFF_Y 0x0f0u
#define DPCM_DIFF_CB 0x0f4u
#define DPCM_DIFF_CR 0x0f8u
#define GBU_CTRL 0x100u
#define GBU_WPTR 0x114u
#define GBU_TCNT_LOW 0x118u
#define GBU_TCNT_HIGH 0x11cu
#define GBU_BBSR 0x140u
#define GBU_BBER 0x144u
#define GBU_BBIR 0x148u
#define GBU_BBHR 0x14cu
#define GBU_FF_RPTR 0x160u
#define BBC_END_ADDR 0x208u
#define BBC_WR_PTR 0x20cu
#define BBC_EXT_ADDR 0x214u
#define BBC_INT_ADDR 0x218u
#define BBC_DATA_CNT 0x21cu
#define BBC_COMMAND 0x220u
#define BBC_BUSY 0x224u
#define BBC_CTRL 0x228u
#define BBC_CUR_POS 0x22cu
#define BBC_BAS_ADDR 0x230u
#define BBC_STRM_CTRL 0x234u
#define SLICE_INFO 0x240u
#define SLICE_POS 0x244u
#define SLICE_DPB_POS 0x248u
#define INST_CTRL_START 0xc00u
#define INST_CTRL_STATUS 0xc04u

#define START_A_PICTURE (1u << 4)
#define STATUS_DONE (1u << 0)
#define STATUS_ERROR (1u << 1)
#define STATUS_EMPTY (1u << 2)
#define MASK_ALL_BUT_DONE_ERROR_EMPTY 0x3f8u
#define CONTROLLER_ON 1u
#define CONTROLLER_RESET (1u << 2)
#define CONTROLLER_STATE 0xf0u /* 0: idle */
#define PAGE_WORDS 64u         /* a 256-byte page in 32-bit words */
#define WAIT_NS 500000000ull   /* half a second: a 1080p picture is some milliseconds */
#define DC_SYMBOLS 12u
#define AC_SYMBOLS 162u

/* The stream is past the caches: a processor writes it once and the unit
 * reads it, with no sync. **The picture is ordinary, cached memory**, because
 * a program reads it with a processor and reading memory past the caches is
 * a trip to DRAM for every load (69 ms to hand a 1080p picture out, against
 * the 10 ms its decoding took: 2026-12-30). The unit does not look in the
 * caches, so what a processor left there is written out when the memory is
 * taken, and the picture's range is dropped from the caches after each decode. */
static struct dma_mem stream, output;
static bool ready;                    /* the unit is on and its controller reset */
static bool sleeps;                   /* the wait for the unit lets others run */
static bool decoding;                 /* a decode is under way: a second caller is told so, since the wait may sleep */
static uint32_t halvings;             /* the unit's own scaling asked for */

void jpudev_set_scale(uint32_t by) {
    halvings = by <= 3u ? by : 0u;
}

void jpudev_wait_sleeping(bool on) {
    sleeps = on;
}
static uint64_t decoded, refused, last_ns, worst_ns;

void jpudev_install(const struct fdt *fdt) {
    jpu_jh7110_install(fdt);
}

/* Waits until the register reads as wanted under the mask; false after `limit`. */
static bool wait_for(uint32_t reg, uint32_t mask, bool nonzero, uint64_t limit) {
    uint64_t until = timer_ns() + limit;
    while (((jpu_jh7110_read(reg) & mask) != 0) != nonzero) {
        if (timer_ns() > until) {
            return false;
        }
        if (sleeps) {
            (void)sched_sleep_until(timer_ns() + 200000ull); /* a fifth of a millisecond: the kernel lock is let go meanwhile */
        }
    }
    return true;
}

/* The unit on, and its controller reset and enabled: once. */
static int make_ready(void) {
    int rc = ready ? KERR_OK : jpu_jh7110_on();
    if (ready || rc != KERR_OK) {
        return rc;
    }
    if (jpu_jh7110_product() != JPU_PRODUCT_CODAJ12) {
        kprintf("jpu: not the unit expected (product %u)\n", jpu_jh7110_product());
        return KERR_NODEV;
    }
    jpu_jh7110_write(INST_CTRL_START, jpu_jh7110_read(INST_CTRL_START) | CONTROLLER_RESET);
    (void)wait_for(INST_CTRL_STATUS, CONTROLLER_STATE, false, WAIT_NS);
    jpu_jh7110_write(INST_CTRL_START, jpu_jh7110_read(INST_CTRL_START) & ~CONTROLLER_RESET);
    jpu_jh7110_write(INST_CTRL_START, CONTROLLER_ON);
    ready = true;
    return KERR_OK;
}

/* Memory of at least `bytes` in one run below 4 GiB, past the caches; what is there is kept when it is enough. */
static int room(struct dma_mem *m, const char *name, uint64_t bytes, bool cached) {
    const struct dma_request want = {.name = name, .bytes = bytes, .one_run = true, .snoops = cached};
    int rc;
    if (m->area != NULL && m->bytes >= bytes) {
        return KERR_OK;
    }
    dma_free(m);
    rc = dma_alloc(&want, m);
    if (rc == KERR_OK && dma_address(m, m->bytes - 1u) > UINT32_MAX) {
        dma_free(m);
        rc = KERR_NOMEM;
    }
    if (rc == KERR_OK && cached) {
        area_sync_for_device(m->area, 0, m->bytes);
    }
    return rc;
}

/* Each component's quantisation table into its place: 64 values, in the file's own order. */
static void load_quant(const struct jpeg_header *h) {
    for (uint32_t c = 0; c < JPEG_COMPONENTS; c++) {
        const struct jpeg_quant *q = &h->quant[h->component[c < h->components ? c : 0].quant];
        jpu_jh7110_write(QMAT_CTRL, 0x03u | c << 6);
        for (uint32_t i = 0; i < 64u; i++) {
            jpu_jh7110_write(QMAT_DATA, q->value[i]);
        }
        jpu_jh7110_write(QMAT_CTRL, 0);
    }
}

/* The four tables the unit keeps, in the order it takes them in every section. */
static const struct jpeg_huffman *table(const struct jpeg_header *h, uint32_t i) {
    const struct jpeg_huffman *const order[4] = {&h->dc[0], &h->dc[1], &h->ac[0], &h->ac[1]};
    return order[i];
}

/* One section of the Huffman memory: the codes' smallest, largest, or their symbols' places, for all four tables. */
static void load_huffman_section(const struct jpeg_header *h, uint32_t which) {
    uint32_t min[JPU_HUFF_LENGTHS], max[JPU_HUFF_LENGTHS], ptr[JPU_HUFF_LENGTHS];
    for (uint32_t t = 0; t < 4u; t++) {
        const uint32_t *words = which == 0 ? min : which == 1 ? max : ptr;
        jpu_plan_huffman(table(h, t), min, max, ptr);
        for (uint32_t i = 0; i < JPU_HUFF_LENGTHS; i++) {
            jpu_jh7110_write(HUFF_DATA, words[i]);
        }
    }
}

/* The symbols of all four tables, each filled up to its room with all-ones. */
static void load_huffman_symbols(const struct jpeg_header *h) {
    for (uint32_t t = 0; t < 4u; t++) {
        const struct jpeg_huffman *of = table(h, t);
        uint32_t most = t < 2u ? DC_SYMBOLS : AC_SYMBOLS;
        for (uint32_t i = 0; i < most; i++) {
            jpu_jh7110_write(HUFF_DATA, of->present && i < of->nsymbols ? jpu_plan_symbol_word(of->symbols[i]) : 0xffffffffu);
        }
    }
}

static void load_huffman(const struct jpeg_header *h) {
    jpu_jh7110_write(HUFF_CTRL, 0x003u);
    load_huffman_section(h, 0);
    jpu_jh7110_write(HUFF_CTRL, 0x403u);
    jpu_jh7110_write(HUFF_ADDR, 0x440u);
    load_huffman_section(h, 1);
    jpu_jh7110_write(HUFF_CTRL, 0x803u);
    jpu_jh7110_write(HUFF_ADDR, 0x880u);
    load_huffman_section(h, 2);
    jpu_jh7110_write(HUFF_CTRL, 0xc03u);
    load_huffman_symbols(h);
    jpu_jh7110_write(HUFF_CTRL, 0);
}

/* One page of the stream loaded into the unit's own buffer by hand; false when the unit never finished. */
static bool load_a_page(uint32_t base, uint32_t page) {
    jpu_jh7110_write(BBC_CUR_POS, page);
    jpu_jh7110_write(BBC_EXT_ADDR, base + page * JPU_PAGE);
    jpu_jh7110_write(BBC_INT_ADDR, (page & 1u) << 6);
    jpu_jh7110_write(BBC_DATA_CNT, PAGE_WORDS);
    jpu_jh7110_write(BBC_COMMAND, 0);
    return wait_for(BBC_BUSY, ~0u, false, WAIT_NS);
}

/* The first two pages by hand, the rest fetched by the unit itself; and its bit reader set where the data begins. */
static bool prime_the_stream(const struct jpu_plan *p, uint32_t base) {
    if (!load_a_page(base, p->page) || !load_a_page(base, p->page + 1u)) {
        return false;
    }
    jpu_jh7110_write(BBC_CUR_POS, p->page + 2u);
    jpu_jh7110_write(BBC_CTRL, 1u);
    jpu_jh7110_write(GBU_WPTR, p->word);
    jpu_jh7110_write(GBU_BBSR, 0);
    jpu_jh7110_write(GBU_BBER, 2u * PAGE_WORDS - 1u);
    jpu_jh7110_write(GBU_BBIR, p->half_mark);
    jpu_jh7110_write(GBU_BBHR, p->half_mark);
    jpu_jh7110_write(GBU_CTRL, 4u);
    jpu_jh7110_write(GBU_FF_RPTR, p->bit);
    return true;
}

/* The picture's shape and the stream's bounds, in the order the unit wants them. */
static void say_the_picture(const struct jpu_plan *p, uint32_t base) {
    jpu_jh7110_write(INTR_MASK, MASK_ALL_BUT_DONE_ERROR_EMPTY);
    jpu_jh7110_write(SLICE_INFO, p->pic_size & 0xffffu); /* the whole picture, whatever the unit scales it to */
    jpu_jh7110_write(SLICE_DPB_POS, p->pic_size & 0xffffu);
    jpu_jh7110_write(SLICE_POS, 0);
    jpu_jh7110_write(PIC_SETMB, 0);
    jpu_jh7110_write(BBC_WR_PTR, base + p->stream_end);
    jpu_jh7110_write(BBC_END_ADDR, base + p->stream_end);
    jpu_jh7110_write(BBC_BAS_ADDR, base);
    jpu_jh7110_write(GBU_TCNT_LOW, 0);
    jpu_jh7110_write(GBU_TCNT_HIGH, 0);
    jpu_jh7110_write(PIC_ERRMB, 0);
    jpu_jh7110_write(PIC_CTRL, p->pic_ctrl);
    jpu_jh7110_write(PIC_SIZE, p->pic_size);
    jpu_jh7110_write(OP_INFO, p->op_info);
    jpu_jh7110_write(MCU_INFO, p->mcu_info);
    jpu_jh7110_write(DPB_CONFIG, p->dpb_config);
    jpu_jh7110_write(RST_INTVAL, p->restart_interval);
    jpu_jh7110_write(SCL_INFO, p->scl_info);
}

/* What is left before the start: the counters cleared, the bit reader let go, and where the picture is written. */
static void say_the_output_and_start(const struct jpu_plan *p) {
    uint32_t luma = (uint32_t)dma_address(&output, 0);
    jpu_jh7110_write(BBC_STRM_CTRL, p->stream_ctrl);
    jpu_jh7110_write(RST_INDEX, 0);
    jpu_jh7110_write(RST_COUNT, 0);
    jpu_jh7110_write(DPCM_DIFF_Y, 0);
    jpu_jh7110_write(DPCM_DIFF_CB, 0);
    jpu_jh7110_write(DPCM_DIFF_CR, 0);
    jpu_jh7110_write(GBU_FF_RPTR, p->bit);
    jpu_jh7110_write(GBU_CTRL, 3u);
    jpu_jh7110_write(ROT_INFO, 0);
    jpu_jh7110_write(DPB_BASE_Y, luma);
    jpu_jh7110_write(DPB_BASE_C, luma + p->luma_bytes);
    jpu_jh7110_write(DPB_BASE_C2, luma + p->luma_bytes);
    jpu_jh7110_write(DPB_YSTRIDE, p->luma_stride);
    jpu_jh7110_write(DPB_CSTRIDE, p->chroma_stride);
    jpu_jh7110_write(CLP_INFO, 0);
    jpu_jh7110_write(PIC_START, START_A_PICTURE);
}

/* Waits for the unit's word on the picture, and leaves it ready for the next. */
static int the_units_word(void) {
    bool said = wait_for(PIC_STATUS, STATUS_DONE | STATUS_ERROR | STATUS_EMPTY, true, WAIT_NS);
    uint32_t status = jpu_jh7110_read(PIC_STATUS);
    if (!said || (status & STATUS_DONE) == 0) {
        kprintf("jpu: %s (status 0x%x, where 0x%x)\n", said ? "the picture is damaged" : "the unit said nothing", status,
                jpu_jh7110_read(PIC_ERRMB));
    }
    jpu_jh7110_write(PIC_STATUS, status);
    jpu_jh7110_write(PIC_START, 0);
    jpu_jh7110_write(INST_CTRL_STATUS, jpu_jh7110_read(INST_CTRL_STATUS) & ~1u);
    return !said ? KERR_TIMEDOUT : (status & STATUS_DONE) != 0 ? KERR_OK : KERR_IO;
}

static uint64_t stream_room_for(uint32_t n) {
    return (((uint64_t)n + JPU_PAGE - 1u) / JPU_PAGE * JPU_PAGE + JPU_STREAM_SLACK + 1023u) / 1024u * 1024u;
}

int jpudev_stage(uint32_t n, uint8_t **at) {
    int rc = n == 0 || n > JPUDEV_FILE_MAX ? KERR_INVAL : room(&stream, "jpu.stream", stream_room_for(n), false);
    *at = rc == KERR_OK ? stream.cpu : NULL;
    return rc;
}

/* Runs the unit over what was prepared. */
static int run(const struct jpeg_header *h, const struct jpu_plan *p) {
    uint32_t base = (uint32_t)dma_address(&stream, 0);
    say_the_picture(p, base);
    load_huffman(h);
    load_quant(h);
    if (!prime_the_stream(p, base)) {
        return KERR_TIMEDOUT;
    }
    say_the_output_and_start(p);
    return the_units_word();
}

/* The staged file's headers read and the unit run over it; nothing but zeros after the file to the end of what the unit may read. */
static int decode_what_is_staged(uint32_t n, struct jpeg_header *h, struct jpu_plan *p) {
    int rc = stream.area == NULL || stream_room_for(n) > stream.bytes ? KERR_INVAL : jpeg_header_parse(stream.cpu, n, h);
    jpeg_header_standard_tables(h);
    rc = rc != KERR_OK ? rc : jpu_plan_make(h, n, p);
    if (rc == KERR_OK) {
        (void)jpu_plan_scale(p, halvings);
    }
    rc = rc != KERR_OK ? rc : make_ready();
    rc = rc != KERR_OK ? rc : room(&output, "jpu.picture", (uint64_t)p->luma_bytes + p->chroma_bytes, true);
    if (rc != KERR_OK) {
        return rc;
    }
    memset((uint8_t *)stream.cpu + n, 0, (size_t)(stream_room_for(n) - n));
    rc = run(h, p);
    area_sync_for_cpu(output.area, 0, (uint64_t)p->luma_bytes + p->chroma_bytes);
    return rc;
}

int jpudev_decode_staged(uint32_t n, struct jpu_picture *out) {
    static struct jpeg_header h; /* 2 KiB of tables: not on a kernel stack; one decode at a time, under the kernel lock */
    struct jpu_plan p;
    uint64_t began = timer_ns();
    int rc;
    if (decoding) {
        return KERR_BUSY;
    }
    decoding = true;
    rc = decode_what_is_staged(n, &h, &p);
    decoding = false;
    if (rc != KERR_OK) {
        refused++;
        return rc;
    }
    last_ns = timer_ns() - began;
    worst_ns = last_ns > worst_ns ? last_ns : worst_ns;
    decoded++;
    *out = (struct jpu_picture){.width = p.scl_info != 0 ? p.width : h.width, .height = p.scl_info != 0 ? p.height : h.height, .rows = p.height, .luma_stride = p.luma_stride,
                                .chroma_stride = p.chroma_stride, .luma_bytes = p.luma_bytes, .chroma_bytes = p.chroma_bytes,
                                .sampling = jpeg_header_sampling(&h), .luma = output.cpu,
                                .chroma = (const uint8_t *)output.cpu + p.luma_bytes, .took_ns = last_ns};
    return KERR_OK;
}

int jpudev_decode(const uint8_t *bytes, uint32_t n, struct jpu_picture *out) {
    uint8_t *at = NULL;
    int rc = jpudev_stage(n, &at);
    if (rc != KERR_OK) {
        refused++;
        return rc;
    }
    memcpy(at, bytes, n);
    return jpudev_decode_staged(n, out);
}

uint32_t jpudev_status(char *out, uint32_t room_) {
    size_t at = kfmt_snprintf(out, room_, "state: %s\nproduct: %u\nrevision: 0x%x\ndecoded: %llu\nrefused: %llu\nlast_us: %llu\nworst_us: %llu\n",
                              ready ? "on" : "off", jpu_jh7110_product(), jpu_jh7110_revision(), (unsigned long long)decoded,
                              (unsigned long long)refused, (unsigned long long)(last_ns / 1000u), (unsigned long long)(worst_ns / 1000u));
    return at < room_ ? (uint32_t)at : room_;
}
