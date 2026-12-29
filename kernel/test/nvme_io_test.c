/* nvme_io: the NVMe command path against a fake queue.
 *
 * The board's queue waits for a completion with the kernel lock released,
 * so a second thread can build a command while the first is in flight. The
 * fake queue here holds the first command open until a second one arrives
 * (or a timeout says none will), then reads the PRP list the way the
 * controller does — during the transfer, not at the doorbell. With the
 * device lock the second command must wait; without it (the control) the
 * first command's list must be found rewritten, which is the board's
 * "right blocks, another buffer's bytes". */
#include "drivers/nvme_io.h"

#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "core/errno.h"
#include "ktest.h"

#define PAGE NVME_PAGE_BYTES
#define HOLD_MS 300

static uint64_t bus(void *self, const void *p) {
    (void)self;
    return (uint64_t)(uintptr_t)p;
}

/* ── the fake queue ───────────────────────────────────────────────────── */

#define MAX_CMDS 16u

struct fakeq {
    pthread_mutex_t mu; /* protects every field below */
    pthread_cond_t cv;
    struct nvme_command cmds[MAX_CMDS];
    uint32_t ncmds;
    uint32_t in_flight, most_in_flight;
    bool hold_first; /* the next command holds its transfer open */
    bool holding;
    uint32_t arrived_while_holding;
    uint64_t list_at_doorbell[3]; /* the first command's list, as submitted */
    uint64_t list_at_transfer[3]; /* ... and as the controller fetched it */
    uint64_t *list;
};

static struct fakeq fq;

/* Waits (HOLD_MS at most) for another command to arrive. */
static void hold_open(void) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += (long)HOLD_MS * 1000000L;
    until.tv_sec += until.tv_nsec / 1000000000L;
    until.tv_nsec %= 1000000000L;
    while (fq.arrived_while_holding == 0 &&
           pthread_cond_timedwait(&fq.cv, &fq.mu, &until) == 0) {
    }
}

/* Records a command and the list it names; the held one waits. */
static int fake_submit(void *self, const struct nvme_command *cmd) {
    bool held;
    (void)self;
    pthread_mutex_lock(&fq.mu);
    if (fq.ncmds < MAX_CMDS) {
        fq.cmds[fq.ncmds++] = *cmd;
    }
    fq.in_flight++;
    fq.most_in_flight = fq.in_flight > fq.most_in_flight ? fq.in_flight : fq.most_in_flight;
    fq.arrived_while_holding += fq.holding ? 1u : 0u;
    held = fq.hold_first;
    fq.hold_first = false;
    pthread_cond_broadcast(&fq.cv);
    if (held) {
        memcpy(fq.list_at_doorbell, fq.list, sizeof fq.list_at_doorbell);
        fq.holding = true;
        hold_open();
        fq.holding = false;
        memcpy(fq.list_at_transfer, fq.list, sizeof fq.list_at_transfer);
    }
    fq.in_flight--;
    pthread_mutex_unlock(&fq.mu);
    return KERR_OK;
}

static uint64_t list_page[NVME_PRP_ENTRIES] __attribute__((aligned(4096)));
static struct nvme_dsm_range range_page[PAGE / sizeof(struct nvme_dsm_range)]
    __attribute__((aligned(4096)));

static pthread_mutex_t device_mu = PTHREAD_MUTEX_INITIALIZER;
static void mutex_take(void *self) {
    pthread_mutex_lock(self);
}
static void mutex_give(void *self) {
    pthread_mutex_unlock(self);
}

static struct nvme_io io;

static void setup(bool locked) {
    memset(list_page, 0, sizeof list_page);
    pthread_mutex_lock(&fq.mu);
    fq.ncmds = fq.in_flight = fq.most_in_flight = fq.arrived_while_holding = 0;
    fq.hold_first = fq.holding = false;
    fq.list = list_page;
    pthread_mutex_unlock(&fq.mu);
    io = (struct nvme_io){.queue = {.submit = fake_submit, .bus = bus, .self = NULL},
                          .prp_list = list_page,
                          .ranges = range_page,
                          .block_size = 4096u,
                          .max_transfer = 2u * 1024u * 1024u};
    if (locked) {
        io.lock = (struct exclusion_port){.take = mutex_take, .give = mutex_give,
                                          .self = &device_mu};
    }
}

/* ── two writers ──────────────────────────────────────────────────────── */

/* Two 4-page buffers: each needs a PRP list (pages 2-4). */
static uint8_t buf_a[4 * PAGE] __attribute__((aligned(4096)));
static uint8_t buf_b[4 * PAGE] __attribute__((aligned(4096)));

static void *write_b(void *arg) {
    (void)arg;
    pthread_mutex_lock(&fq.mu);
    while (!fq.holding) {
        pthread_cond_wait(&fq.cv, &fq.mu);
    }
    pthread_mutex_unlock(&fq.mu);
    KTEST_CHECK(nvme_io_transfer(&io, NVME_IO_WRITE, 100, 4, buf_b) == KERR_OK);
    return NULL;
}

/* A writes blocks 0-3 from buf_a; B writes 100-103 from buf_b while A's
 * transfer is open. Returns whether A's list was rewritten under it or
 * two commands were in flight at once. */
static bool second_writer_tears_the_first(bool locked) {
    pthread_t other;
    setup(locked);
    fq.hold_first = true;
    pthread_create(&other, NULL, write_b, NULL);
    KTEST_CHECK(nvme_io_transfer(&io, NVME_IO_WRITE, 0, 4, buf_a) == KERR_OK);
    pthread_join(other, NULL);
    KTEST_CHECK(fq.list_at_doorbell[0] == (uint64_t)(uintptr_t)(buf_a + PAGE));
    KTEST_CHECK(fq.list_at_doorbell[2] == (uint64_t)(uintptr_t)(buf_a + 3 * PAGE));
    return memcmp(fq.list_at_doorbell, fq.list_at_transfer, sizeof fq.list_at_doorbell) != 0 ||
           fq.most_in_flight > 1u;
}

static void test_a_second_command_waits_for_the_first(void) {
    KTEST_CHECK(!second_writer_tears_the_first(true));
    KTEST_CHECK(fq.ncmds == 2u && fq.cmds[1].cdw10 == 100u);
}

/* The control: unlocked, B's list overwrites A's while A is in flight, so
 * the controller would write B's pages 2-4 at A's blocks 1-3. */
static void test_control_without_the_lock_the_list_is_rewritten(void) {
    KTEST_CHECK(second_writer_tears_the_first(false));
    KTEST_CHECK(fq.list_at_transfer[0] == (uint64_t)(uintptr_t)(buf_b + PAGE));
}

/* ── one caller: what goes into the commands ──────────────────────────── */

static void test_a_buffer_within_one_page_needs_no_prp2(void) {
    uint64_t list[NVME_PRP_ENTRIES] = {0};
    KTEST_CHECK(nvme_describe_buffer(0x10000, 4096, list, 0x90000) == 0);
    KTEST_CHECK(nvme_describe_buffer(0x10008, 4088, list, 0x90000) == 0);
}

static void test_two_pages_name_the_second_directly(void) {
    uint64_t list[NVME_PRP_ENTRIES] = {0};
    KTEST_CHECK(nvme_describe_buffer(0x10000, 8192, list, 0x90000) == 0x11000);
    /* eight bytes in: 4088 in the first page, the last 8 in the next */
    KTEST_CHECK(nvme_describe_buffer(0x10008, 4096, list, 0x90000) == 0x11000);
    KTEST_CHECK(list[0] == 0);
}

static void test_more_pages_go_through_the_list(void) {
    uint64_t list[NVME_PRP_ENTRIES] = {0};
    KTEST_CHECK(nvme_describe_buffer(0x10000, 4 * 4096, list, 0x90000) == 0x90000);
    KTEST_CHECK(list[0] == 0x11000 && list[1] == 0x12000 && list[2] == 0x13000);
    KTEST_CHECK(list[3] == 0);
}

static void test_a_long_request_is_split_under_one_hold(void) {
    setup(true);
    io.max_transfer = 2u * 4096u;
    KTEST_CHECK(nvme_io_transfer(&io, NVME_IO_READ, 50, 5, buf_a) == KERR_OK);
    KTEST_CHECK(fq.ncmds == 3u);
    KTEST_CHECK(fq.cmds[0].cdw10 == 50u && fq.cmds[0].cdw12 == 1u);
    KTEST_CHECK(fq.cmds[1].cdw10 == 52u && fq.cmds[1].prp1 == (uint64_t)(uintptr_t)(buf_a + 2 * PAGE));
    KTEST_CHECK(fq.cmds[2].cdw10 == 54u && fq.cmds[2].cdw12 == 0u);
    KTEST_CHECK(fq.cmds[0].opcode == NVME_IO_READ && fq.cmds[0].namespace_id == 1u);
}

static void test_a_transfer_larger_than_a_block_size_allows_is_refused(void) {
    setup(true);
    io.max_transfer = 2048u; /* smaller than one block: nothing fits */
    KTEST_CHECK(nvme_io_transfer(&io, NVME_IO_READ, 0, 1, buf_a) == KERR_INVAL);
    KTEST_CHECK(fq.ncmds == 0u);
}

/* ── flush ────────────────────────────────────────────────────────────── */

static void test_a_volatile_cache_gets_a_flush_command(void) {
    setup(true);
    io.volatile_cache = true;
    KTEST_CHECK(nvme_io_flush(&io) == KERR_OK);
    KTEST_CHECK(fq.ncmds == 1u);
    KTEST_CHECK(fq.cmds[0].opcode == NVME_IO_FLUSH && fq.cmds[0].namespace_id == 1u);
    KTEST_CHECK(fq.cmds[0].prp1 == 0 && fq.cmds[0].cdw10 == 0);
    KTEST_CHECK(io.flushes == 1u);
}

static void test_no_volatile_cache_sends_nothing(void) {
    setup(true);
    io.volatile_cache = false;
    KTEST_CHECK(nvme_io_flush(&io) == KERR_OK);
    KTEST_CHECK(fq.ncmds == 0u && io.flushes == 0u);
}

static void test_a_health_page_gives_its_temperatures(void) {
    uint8_t page[NVME_HEALTH_BYTES] = {0};
    int32_t mdeg[NVME_TEMPERATURES];
    KTEST_CHECK(nvme_health_temperatures(page, mdeg) == 0u && mdeg[0] == INT32_MIN);
    page[1] = 0x3b, page[2] = 0x01;     /* 315 K: 41.85 degrees */
    page[200] = 0x40, page[201] = 0x01; /* sensor 1: 320 K */
    page[204] = 0xff, page[205] = 0xff; /* sensor 3: nothing a drive can be at */
    page[214] = 0x2c, page[215] = 0x01; /* sensor 8: 300 K */
    KTEST_CHECK(nvme_health_temperatures(page, mdeg) == 3u);
    KTEST_CHECK(mdeg[0] == 41850 && mdeg[1] == 46850 && mdeg[8] == 26850);
    KTEST_CHECK(mdeg[2] == INT32_MIN && mdeg[3] == INT32_MIN);
    page[1] = 0xd5, page[2] = 0x00; /* 213 K: -60.15 degrees, below what is believed */
    KTEST_CHECK(nvme_health_temperatures(page, mdeg) == 2u && mdeg[0] == INT32_MIN);
}

static void test_identify_says_whether_the_cache_is_volatile(void) {
    uint8_t page[4096] = {0};
    KTEST_CHECK(!nvme_identify_volatile_cache(page));
    page[NVME_IDENTIFY_VWC] = 1u;
    KTEST_CHECK(nvme_identify_volatile_cache(page));
    page[NVME_IDENTIFY_VWC] = 0xfeu; /* the other bits are not VWC */
    KTEST_CHECK(!nvme_identify_volatile_cache(page));
    page[NVME_IDENTIFY_VWC - 1u] = 0xffu;
    page[NVME_IDENTIFY_VWC + 1u] = 0xffu;
    KTEST_CHECK(!nvme_identify_volatile_cache(page)); /* its neighbours neither */
}

/* ── deallocate ───────────────────────────────────────────────────────── */

static void test_deallocate_names_one_range(void) {
    setup(true);
    KTEST_CHECK(nvme_io_deallocate(&io, 0x123456789ull, 77) == KERR_OK);
    KTEST_CHECK(fq.ncmds == 1u && fq.cmds[0].opcode == NVME_IO_DSM);
    KTEST_CHECK(fq.cmds[0].cdw11 == NVME_DSM_DEALLOCATE && fq.cmds[0].cdw10 == 0u);
    KTEST_CHECK(fq.cmds[0].prp1 == (uint64_t)(uintptr_t)range_page);
    KTEST_CHECK(range_page[0].lba == 0x123456789ull && range_page[0].blocks == 77u);
}

/* ── whose completion ─────────────────────────────────────────────────── */

static void test_a_completion_is_taken_only_by_its_own_command(void) {
    struct nvme_completion c = {.command_id = 7, .status = 1}; /* phase 1, success */
    KTEST_CHECK(nvme_completion_state(&c, true, 7) == NVME_CQ_OURS);
    KTEST_CHECK(nvme_completion_state(&c, true, 8) == NVME_CQ_FOREIGN);
    KTEST_CHECK(nvme_completion_state(&c, false, 7) == NVME_CQ_EMPTY); /* last pass's */
    c.status = 0;
    KTEST_CHECK(nvme_completion_state(&c, true, 7) == NVME_CQ_EMPTY);
    KTEST_CHECK(nvme_completion_state(&c, false, 9) == NVME_CQ_FOREIGN);
}

int main(void) {
    pthread_mutex_init(&fq.mu, NULL);
    pthread_cond_init(&fq.cv, NULL);
    KTEST_RUN(test_a_second_command_waits_for_the_first);
    KTEST_RUN(test_control_without_the_lock_the_list_is_rewritten);
    KTEST_RUN(test_a_buffer_within_one_page_needs_no_prp2);
    KTEST_RUN(test_two_pages_name_the_second_directly);
    KTEST_RUN(test_more_pages_go_through_the_list);
    KTEST_RUN(test_a_long_request_is_split_under_one_hold);
    KTEST_RUN(test_a_transfer_larger_than_a_block_size_allows_is_refused);
    KTEST_RUN(test_a_volatile_cache_gets_a_flush_command);
    KTEST_RUN(test_no_volatile_cache_sends_nothing);
    KTEST_RUN(test_a_health_page_gives_its_temperatures);
    KTEST_RUN(test_identify_says_whether_the_cache_is_volatile);
    KTEST_RUN(test_deallocate_names_one_range);
    KTEST_RUN(test_a_completion_is_taken_only_by_its_own_command);
    return ktest_failures();
}
