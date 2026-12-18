/* The named-object registry (core/kobject.h, plan K1).
 *
 * **What the registry promises is what is tested:** an id names one object
 * for the boot (a stale id finds nothing, never the slot's next tenant), a
 * full table refuses and counts, names are cut and made printable, and
 * iteration sees exactly the objects of the type asked for. */
#include "core/kobject.h"
#include "ktest.h"
#include <stdlib.h>
#include <string.h>

static void register_find_unregister(void) {
    kobject_init();
    struct kobject t = {0};
    uint32_t id = kobject_register(&t, KOBJ_THREAD, 7, "worker");
    KTEST_CHECK(id != 0 && t.id == id);
    KTEST_CHECK(kobject_find(id) == &t);
    KTEST_CHECK(t.owner == 7 && t.type == KOBJ_THREAD);
    KTEST_CHECK_STR(t.name, "worker");
    kobject_unregister(&t);
    KTEST_CHECK(t.id == 0);
    KTEST_CHECK(kobject_find(id) == 0);
}

/* A slot's next tenant gets a different id: the old id must not find it. */
static void stale_id_never_finds_the_next_tenant(void) {
    kobject_init();
    struct kobject a = {0}, b = {0};
    uint32_t old = kobject_register(&a, KOBJ_AREA, 0, "a");
    kobject_unregister(&a);
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) { /* walk the hint back round to a's slot */
        struct kobject tmp = {0};
        if (kobject_register(&tmp, KOBJ_AREA, 0, "x") == 0) {
            break;
        }
        if ((tmp.id & (KOBJ_SLOTS - 1u)) == (old & (KOBJ_SLOTS - 1u))) {
            kobject_unregister(&tmp);
            break;
        }
        kobject_unregister(&tmp);
    }
    uint32_t again = kobject_register(&b, KOBJ_AREA, 0, "b");
    KTEST_CHECK(again != 0 && again != old);
    KTEST_CHECK(kobject_find(old) == 0);
    KTEST_CHECK(kobject_find(again) == &b);
}

static void names_are_cut_and_made_printable(void) {
    kobject_init();
    struct kobject o = {0};
    kobject_register(&o, KOBJ_DEVICE, 0, "0123456789abcdef0123456789abcdefXYZ");
    KTEST_CHECK(strlen(o.name) == KOBJ_NAME_MAX - 1u);
    KTEST_CHECK_STR(o.name, "0123456789abcdef0123456789abcde");
    kobject_set_name(&o, "a\x1b[31mred\x7f\n");
    KTEST_CHECK_STR(o.name, "a?[31mred??");
    kobject_set_name(&o, NULL);
    KTEST_CHECK_STR(o.name, "");
    kobject_set_name(&o, "na\xc3\xafve"); /* UTF-8 is kept: it is not a control byte */
    KTEST_CHECK_STR(o.name, "na\xc3\xafve");
}

static void refusals(void) {
    kobject_init();
    struct kobject o = {0};
    KTEST_CHECK(kobject_register(&o, KOBJ_NONE, 0, "x") == 0);
    KTEST_CHECK(kobject_register(&o, KOBJ_TYPE_COUNT, 0, "x") == 0);
    KTEST_CHECK(kobject_register(NULL, KOBJ_THREAD, 0, "x") == 0);
    KTEST_CHECK(kobject_register(&o, KOBJ_THREAD, 0, "x") != 0);
    KTEST_CHECK(kobject_register(&o, KOBJ_THREAD, 0, "again") == 0); /* already registered */
    KTEST_CHECK(kobject_find(0) == 0);
    struct kobject never = {0};
    kobject_unregister(&never); /* harmless */
    struct kobject forged = o;  /* a copy carrying a live id must not unregister o */
    kobject_unregister(&forged);
    KTEST_CHECK(kobject_find(o.id) == &o);
}

/* A full table refuses with 0 and counts it; freeing one slot lets the next in. */
static void a_full_table_refuses_and_counts(void) {
    kobject_init();
    struct kobject *all = calloc(KOBJ_SLOTS + 1u, sizeof *all);
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) {
        KTEST_CHECK(kobject_register(&all[i], KOBJ_AREA, 0, "fill") != 0);
    }
    KTEST_CHECK(kobject_register(&all[KOBJ_SLOTS], KOBJ_AREA, 0, "one too many") == 0);
    KTEST_CHECK(kobject_stats().registry_full == 1u);
    KTEST_CHECK(kobject_stats().live[KOBJ_AREA] == KOBJ_SLOTS);
    kobject_unregister(&all[100]);
    KTEST_CHECK(kobject_register(&all[KOBJ_SLOTS], KOBJ_AREA, 0, "now it fits") != 0);
    free(all);
}

static bool count_and_stop_at(const struct kobject *o, void *ctx) {
    int *left = ctx;
    (void)o;
    return --*left > 0;
}

static bool collect_names(const struct kobject *o, void *ctx) {
    char *out = ctx;
    strcat(out, o->name);
    strcat(out, ",");
    return true;
}

static void iteration_by_type_and_early_stop(void) {
    kobject_init();
    struct kobject t1 = {0}, t2 = {0}, p = {0}, irq = {0};
    kobject_register(&t1, KOBJ_THREAD, 1, "t1");
    kobject_register(&p, KOBJ_PROCESS, 1, "p");
    kobject_register(&t2, KOBJ_THREAD, 1, "t2");
    kobject_register(&irq, KOBJ_IRQ, 0, "nvme0_irq");
    char names[128] = "";
    KTEST_CHECK(kobject_each(KOBJ_THREAD, collect_names, names) == 2);
    KTEST_CHECK_STR(names, "t1,t2,");
    names[0] = '\0';
    KTEST_CHECK(kobject_each(KOBJ_NONE, collect_names, names) == 4);
    int left = 2;
    KTEST_CHECK(kobject_each(KOBJ_NONE, count_and_stop_at, &left) == 2);
    KTEST_CHECK(kobject_stats().live[KOBJ_THREAD] == 2 && kobject_stats().registered == 4);
    KTEST_CHECK_STR(kobject_type_name(KOBJ_IRQ), "irq");
    KTEST_CHECK_STR(kobject_type_name(999), "?");
}

/* Ten thousand register/unregister cycles on one slot never produce id 0 or
 * reuse an id (the generation moves on, and wraps past 0). */
static void ids_never_zero_and_never_repeat_on_one_slot(void) {
    kobject_init();
    uint32_t prev = 0;
    for (int i = 0; i < 10000; i++) {
        struct kobject o = {0};
        uint32_t id = kobject_register(&o, KOBJ_THREAD, 0, "cycle");
        KTEST_CHECK(id != 0 && id != prev);
        prev = id;
        kobject_unregister(&o);
    }
}

int main(void) {
    KTEST_RUN(register_find_unregister);
    KTEST_RUN(stale_id_never_finds_the_next_tenant);
    KTEST_RUN(names_are_cut_and_made_printable);
    KTEST_RUN(refusals);
    KTEST_RUN(a_full_table_refuses_and_counts);
    KTEST_RUN(iteration_by_type_and_early_stop);
    KTEST_RUN(ids_never_zero_and_never_repeat_on_one_slot);
    return ktest_failures();
}
