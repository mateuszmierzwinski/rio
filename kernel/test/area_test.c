/* Areas (core/area.h), over a memory whose every frame is watched. */
#include "core/area.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define FRAMES 4096u
#define BASE 0x40000000ull

static uint8_t used[FRAMES];
static uint32_t taken, flushed, unmapped, records;
static int32_t takes_left, records_left;
static bool scattered; /* single frames come from every other place */

static void *take_record(uint32_t bytes) {
    if (records_left == 0) {
        return NULL;
    }
    records_left--;
    records++;
    return calloc(1, bytes);
}

static void give_record(void *p) {
    records--;
    free(p);
}

static bool is_free(uint32_t at, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        if (at + i >= FRAMES || used[at + i] != 0) {
            return false;
        }
    }
    return true;
}

static int take(uint32_t pages, phys_t *phys) {
    uint32_t step = scattered && pages == 1 ? 2u : 1u;
    if (takes_left == 0) {
        return KERR_NOMEM;
    }
    takes_left--;
    for (uint32_t at = 0; at < FRAMES; at += step) {
        if (is_free(at, pages)) {
            memset(&used[at], 1, pages);
            taken += pages;
            *phys = BASE + (phys_t)at * AREA_PAGE;
            return KERR_OK;
        }
    }
    return KERR_NOMEM;
}

static void give(phys_t phys, uint32_t pages) {
    uint32_t at = (uint32_t)((phys - BASE) / AREA_PAGE);
    for (uint32_t i = 0; i < pages; i++) {
        KTEST_CHECK(at + i < FRAMES && used[at + i] == 1); /* never twice, never another's */
        used[at + i] = 0;
    }
    taken -= pages;
}

static void flush(phys_t phys, uint64_t bytes) {
    (void)phys;
    flushed += (uint32_t)(bytes / AREA_PAGE);
}

static void unmap(struct area *a) {
    a->kernel_map = NULL;
    unmapped++;
}

static uint32_t breaths;

static void breathe(void) {
    breaths++;
}

static const struct area_ports ports = {take_record, give_record, take, give, flush, unmap, breathe};

static struct area *make(enum area_lock lock, enum area_cache cache, uint64_t bytes) {
    struct area *a = NULL;
    struct area_request want = {"test", bytes, lock, cache, 7};
    KTEST_CHECK(area_create(&want, &a) == KERR_OK && a != NULL);
    return a;
}

static void nothing_is_left(void) {
    KTEST_CHECK(taken == 0 && records == 0 && area_stats().live == 0 && area_stats().pages == 0 &&
                area_stats().waiting == 0 && kobject_stats().live[KOBJ_AREA] == 0);
}

static void a_locked_area_has_all_its_frames(void) {
    struct area *a = make(AREA_FULL_LOCK, AREA_CACHED, 3u * AREA_PAGE - 5u);
    phys_t at = 0;
    uint64_t run = 0;
    KTEST_CHECK(a->pages == 3 && a->backed == 3 && taken == 3 && flushed == 0);
    KTEST_CHECK(a->object.owner == 7 && strcmp(a->object.name, "test") == 0 && area_find(a->object.id) == a);
    KTEST_CHECK(area_phys(a, AREA_PAGE + 5u, &at, &run) == KERR_OK && at == BASE + AREA_PAGE + 5u);
    KTEST_CHECK(run == 2u * AREA_PAGE - 5u);
    KTEST_CHECK(area_phys(a, 3u * AREA_PAGE, &at, &run) == KERR_INVAL);
    KTEST_CHECK(area_phys(a, UINT64_MAX, &at, &run) == KERR_INVAL);
    KTEST_CHECK(area_delete(a) == KERR_OK);
    nothing_is_left();
}

static void walking_a_scattered_one(void) {
    struct area *a;
    uint64_t at, run = 0, pieces = 0;
    phys_t phys = 0;
    scattered = true;
    a = make(AREA_FULL_LOCK, AREA_CACHED, 10u * AREA_PAGE);
    for (at = 0; at < 10u * AREA_PAGE; at += run) {
        KTEST_CHECK(area_phys(a, at, &phys, &run) == KERR_OK && run == AREA_PAGE);
        pieces++;
    }
    KTEST_CHECK(pieces == 10);
    scattered = false;
    (void)area_delete(a);
    a = make(AREA_CONTIGUOUS, AREA_CACHED, 10u * AREA_PAGE);
    KTEST_CHECK(area_phys(a, 0, &phys, &run) == KERR_OK && run == 10u * AREA_PAGE);
    (void)area_delete(a);
    nothing_is_left();
}

static void frames_at_the_first_touch(void) {
    struct area *a = make(AREA_NO_LOCK, AREA_CACHED, 8u * AREA_PAGE);
    phys_t one = 0, again = 0;
    uint64_t run = 0;
    KTEST_CHECK(taken == 0 && a->backed == 0);
    KTEST_CHECK(area_page(a, 5u * AREA_PAGE, &one) == KERR_OK && taken == 1);
    KTEST_CHECK(area_page(a, 5u * AREA_PAGE + 9u, &again) == KERR_OK && again == one && taken == 1);
    KTEST_CHECK(area_page(a, 8u * AREA_PAGE, &one) == KERR_INVAL);
    KTEST_CHECK(area_phys(a, 5u * AREA_PAGE, &one, &run) == KERR_INVAL); /* no device may see it */
    takes_left = 0;
    KTEST_CHECK(area_page(a, 0, &one) == KERR_NOMEM && a->backed == 1);
    takes_left = -1;
    (void)area_delete(a);
    nothing_is_left();
}

static void the_last_holder_frees_it(void) {
    struct area *a = make(AREA_FULL_LOCK, AREA_CACHED, AREA_PAGE);
    area_get(a); /* a device is at work */
    a->kernel_map = a;
    KTEST_CHECK(area_delete(a) == KERR_OK && taken == 1 && area_stats().waiting == 1);
    KTEST_CHECK(area_delete(a) == KERR_INVAL && taken == 1 && area_stats().deleted_twice == 1);
    unmapped = 0;
    area_put(a);
    KTEST_CHECK(unmapped == 1);
    nothing_is_left();
}

/* A part is the same frames, takes none of its own, keeps the whole alive,
 * and gives nothing back itself. */
static void a_part_shares_the_frames(void) {
    struct area *whole = make(AREA_FULL_LOCK, AREA_CACHED, 8u * AREA_PAGE), *part = NULL, *none = NULL;
    phys_t in_whole = 0, in_part = 0;
    uint64_t run = 0;
    KTEST_CHECK(area_part(whole, 2u * AREA_PAGE, 3u * AREA_PAGE, "part", 0, &part) == KERR_OK && taken == 8);
    KTEST_CHECK(part->pages == 3 && part->lock == AREA_FULL_LOCK && part->cache == AREA_CACHED);
    KTEST_CHECK(area_phys(whole, 3u * AREA_PAGE + 5u, &in_whole, &run) == KERR_OK);
    KTEST_CHECK(area_phys(part, AREA_PAGE + 5u, &in_part, &run) == KERR_OK && in_part == in_whole);
    KTEST_CHECK(area_part(whole, 100u, AREA_PAGE, "part", 0, &none) == KERR_INVAL && none == NULL);
    KTEST_CHECK(area_part(whole, 6u * AREA_PAGE, 3u * AREA_PAGE, "part", 0, &none) == KERR_INVAL);
    KTEST_CHECK(area_part(whole, 0, 0, "part", 0, &none) == KERR_INVAL);
    KTEST_CHECK(area_delete(whole) == KERR_OK && taken == 8); /* the part holds it */
    KTEST_CHECK(area_delete(part) == KERR_OK);
    nothing_is_left();
}

static void a_part_of_frames_to_come_is_refused(void) {
    struct area *lazy = make(AREA_NO_LOCK, AREA_CACHED, 4u * AREA_PAGE), *none = NULL;
    KTEST_CHECK(area_part(lazy, 0, AREA_PAGE, "part", 0, &none) == KERR_INVAL);
    (void)area_delete(lazy);
    nothing_is_left();
}

static void uncached_memory_is_flushed_before_and_after(void) {
    struct area *a;
    flushed = 0;
    a = make(AREA_CONTIGUOUS, AREA_UNCACHED, 4u * AREA_PAGE);
    KTEST_CHECK(flushed == 4);
    (void)area_delete(a);
    KTEST_CHECK(flushed == 8);
    nothing_is_left();
}

static void what_makes_no_sense(void) {
    static const struct area_request bad[] = {
        {NULL, AREA_PAGE, AREA_FULL_LOCK, AREA_CACHED, 0},
        {"", AREA_PAGE, AREA_FULL_LOCK, AREA_CACHED, 0},
        {"x", 0, AREA_FULL_LOCK, AREA_CACHED, 0},
        {"x", AREA_MAX_BYTES + 1u, AREA_FULL_LOCK, AREA_CACHED, 0},
        {"x", UINT64_MAX, AREA_FULL_LOCK, AREA_CACHED, 0},
        {"x", AREA_PAGE, (enum area_lock)3, AREA_CACHED, 0},
        {"x", AREA_PAGE, AREA_FULL_LOCK, (enum area_cache)2, 0},
        {"x", AREA_PAGE, AREA_NO_LOCK, AREA_UNCACHED, 0},
    };
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct area *a = (struct area *)&ports;
        KTEST_CHECK(area_create(&bad[i], &a) == KERR_INVAL && a == NULL);
    }
    nothing_is_left();
}

/* Whatever is missing, and whenever: nothing stays behind. */
static void running_out(void) {
    struct area_request want = {"big", 20u * AREA_PAGE, AREA_FULL_LOCK, AREA_UNCACHED, 0};
    struct area *a = NULL;
    for (int32_t left = 0; left < 20; left++) {
        takes_left = left;
        KTEST_CHECK(area_create(&want, &a) == KERR_NOMEM && a == NULL);
        nothing_is_left();
    }
    takes_left = -1;
    records_left = 0;
    KTEST_CHECK(area_create(&want, &a) == KERR_NOMEM);
    records_left = -1;
    want.bytes = (uint64_t)(FRAMES + 1u) * AREA_PAGE;
    KTEST_CHECK(area_create(&want, &a) == KERR_NOMEM);
    nothing_is_left();
}

static void a_full_registry_refuses(void) {
    static struct kobject filler[KOBJ_SLOTS];
    struct area_request want = {"one too many", AREA_PAGE, AREA_FULL_LOCK, AREA_CACHED, 0};
    struct area *a = NULL;
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) {
        (void)kobject_register(&filler[i], KOBJ_DEVICE, 0, "filler");
    }
    KTEST_CHECK(area_create(&want, &a) == KERR_NOSPC && a == NULL);
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) {
        kobject_unregister(&filler[i]);
    }
    nothing_is_left();
}

static bool count(const struct area *a, void *ctx) {
    (void)a;
    return ++*(uint32_t *)ctx < 3u;
}

static void listing_and_taking_from_the_middle(void) {
    struct area *a[5];
    uint32_t seen = 0;
    for (uint32_t i = 0; i < 5; i++) {
        a[i] = make(AREA_NO_LOCK, AREA_CACHED, AREA_PAGE);
    }
    area_each(count, &seen);
    KTEST_CHECK(seen == 3); /* it said stop */
    (void)area_delete(a[2]);
    (void)area_delete(a[4]);
    (void)area_delete(a[0]);
    seen = 0;
    area_each(count, &seen);
    KTEST_CHECK(seen == 2 && area_find(a[1]->object.id) == a[1] && area_find(0x7fffffffu) == NULL);
    (void)area_delete(a[1]);
    (void)area_delete(a[3]);
    nothing_is_left();
}

static void handing_over(void) {
    struct area *a = make(AREA_CONTIGUOUS, AREA_CACHED, 200u * AREA_PAGE);
    flushed = breaths = 0;
    area_sync_for_device(a, 0, 200u * AREA_PAGE);
    KTEST_CHECK(flushed == 200 && breaths == 3);
    flushed = 0;
    area_sync_for_cpu(a, 198u * AREA_PAGE, UINT64_MAX); /* cut at the end */
    KTEST_CHECK(flushed == 2);
    area_sync_for_cpu(a, 200u * AREA_PAGE, 1);
    area_sync_for_cpu(a, 0, 0);
    KTEST_CHECK(flushed == 2);
    (void)area_delete(a);
    a = make(AREA_FULL_LOCK, AREA_UNCACHED, 2u * AREA_PAGE);
    flushed = 0;
    area_sync_for_device(a, 0, 2u * AREA_PAGE);
    KTEST_CHECK(flushed == 0); /* it is never in a cache */
    (void)area_delete(a);
    nothing_is_left();
}

static void an_owner_ends(void) {
    struct area_request mine = {"mine", AREA_PAGE, AREA_FULL_LOCK, AREA_CACHED, 42};
    struct area *a[4], *other = make(AREA_FULL_LOCK, AREA_CACHED, AREA_PAGE);
    for (uint32_t i = 0; i < 4; i++) {
        KTEST_CHECK(area_create(&mine, &a[i]) == KERR_OK);
    }
    area_get(a[1]); /* a device is at work on one */
    (void)area_delete(a[2]);
    KTEST_CHECK(area_drop_owner(42) == 3 && area_stats().live == 2 && area_stats().waiting == 1);
    KTEST_CHECK(area_drop_owner(42) == 0);
    area_put(a[1]);
    (void)area_delete(other);
    nothing_is_left();
}

/* Ten thousand steps that nobody planned. */
static void a_long_life(void) {
    struct area *held[40] = {0};
    uint32_t rng = 12345;
    for (uint32_t step = 0; step < 10000u; step++) {
        uint32_t i;
        rng = rng * 1664525u + 1013904223u;
        i = (rng >> 8) % 40u;
        scattered = (rng >> 20 & 1u) != 0;
        if (held[i] != NULL) {
            (void)area_delete(held[i]);
            held[i] = NULL;
        } else {
            enum area_lock lock = (enum area_lock)((rng >> 16) % 3u);
            enum area_cache cache = lock == AREA_NO_LOCK ? AREA_CACHED : (enum area_cache)(rng >> 24 & 1u);
            struct area_request want = {"walk", ((rng >> 10) % 60u + 1u) * 3000u, lock, cache, i};
            phys_t phys = 0;
            if (area_create(&want, &held[i]) == KERR_OK) {
                (void)area_page(held[i], 0, &phys);
            }
        }
    }
    for (uint32_t i = 0; i < 40; i++) {
        if (held[i] != NULL) {
            (void)area_delete(held[i]);
        }
    }
    scattered = false;
    nothing_is_left();
}

int main(void) {
    kobject_init();
    area_init(&ports);
    takes_left = records_left = -1;
    KTEST_RUN(a_locked_area_has_all_its_frames);
    KTEST_RUN(walking_a_scattered_one);
    KTEST_RUN(frames_at_the_first_touch);
    KTEST_RUN(the_last_holder_frees_it);
    KTEST_RUN(a_part_shares_the_frames);
    KTEST_RUN(a_part_of_frames_to_come_is_refused);
    KTEST_RUN(uncached_memory_is_flushed_before_and_after);
    KTEST_RUN(what_makes_no_sense);
    KTEST_RUN(running_out);
    KTEST_RUN(a_full_registry_refuses);
    KTEST_RUN(listing_and_taking_from_the_middle);
    KTEST_RUN(handing_over);
    KTEST_RUN(an_owner_ends);
    KTEST_RUN(a_long_life);
    return ktest_failures();
}
