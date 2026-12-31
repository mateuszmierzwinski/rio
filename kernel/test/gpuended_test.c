/* gpuended: the record of the GPU jobs the firmware ended. */
#include <string.h>

#include "core/gpuended.h"
#include "ktest.h"

static struct gpuended_job a_job(uint64_t ns, uint32_t job, uint32_t pid) {
    struct gpuended_job j = {.ns = ns, .kind = "geometry", .why = "it hung the GPU", .job = job, .ctx = 3, .pid = pid, .reason = 3};
    return j;
}

static void test_nothing_ended(void) {
    struct gpuended e = {0};
    char text[512];
    uint32_t n = gpuended_text(&e, text, sizeof text);
    KTEST_CHECK(n == strlen(text));
    KTEST_CHECK_STR(text, "ended_by_firmware: 0 jobs, 0 of them named the cause, in 0 events\n");
}

/* A hang ends the program's queued jobs too, each named a cause: one event, its first job the one kept. */
static void test_a_run_of_causes_is_one_event(void) {
    struct gpuended e = {0};
    struct gpuended_job j;
    char text[1024];
    for (uint32_t i = 0; i < 5; i++) {
        j = a_job(40ull * 1000000000ull + i * 200000000ull, 100 + i, 77);
        gpuended_note(&e, &j, true);
    }
    KTEST_CHECK(e.n == 5 && e.guilty_n == 5 && e.events == 1 && e.guilty.job == 100 && e.last.job == 104);
    j = a_job(43ull * 1000000000ull, 200, 78); /* more than a second after the last of the run: another event */
    gpuended_note(&e, &j, true);
    KTEST_CHECK(e.events == 2 && e.guilty.job == 200 && e.guilty.pid == 78);
    (void)gpuended_text(&e, text, sizeof text);
    KTEST_CHECK(strstr(text, "ended_by_firmware: 6 jobs, 6 of them named the cause, in 2 events\n") != NULL);
    KTEST_CHECK(strstr(text, "ended_last: a geometry job (200) of context 3, process 78, 43 s after boot: it hung the GPU (3)\n") != NULL);
    KTEST_CHECK(strstr(text, "ended_cause: a geometry job (200)") != NULL);
}

/* A bystander's job is counted and is the last, and is nobody's cause. */
static void test_a_bystander_is_no_cause(void) {
    struct gpuended e = {0};
    struct gpuended_job j = a_job(5000000000ull, 9, 12);
    char text[1024];
    j.why = "another hung the GPU";
    gpuended_note(&e, &j, false);
    KTEST_CHECK(e.n == 1 && e.guilty_n == 0 && e.events == 0);
    (void)gpuended_text(&e, text, sizeof text);
    KTEST_CHECK(strstr(text, "ended_last: ") != NULL && strstr(text, "ended_cause") == NULL);
}

static void test_a_fault_says_where(void) {
    struct gpuended e = {0};
    struct gpuended_job j = a_job(1000000000ull, 1, 2);
    char text[1024];
    j.fault = true;
    strcpy(j.where, "0xd0, below every mapping");
    gpuended_note(&e, &j, true);
    (void)gpuended_text(&e, text, sizeof text);
    KTEST_CHECK(strstr(text, "it hung the GPU (3), at GPU address 0xd0, below every mapping\n") != NULL);
}

/* Too little room: what fits, ended, never past it; a job with no words for its kind or reason still prints. */
static void test_little_room_and_missing_words(void) {
    struct gpuended e = {0};
    struct gpuended_job j = a_job(1000000000ull, 1, 2);
    char text[64], guard[4] = "XYZ";
    j.kind = NULL, j.why = NULL;
    gpuended_note(&e, &j, true);
    memset(text, '#', sizeof text);
    KTEST_CHECK(gpuended_text(&e, text, 40) <= 40 && text[39] == '\0' && text[40] == '#' && strcmp(guard, "XYZ") == 0);
    KTEST_CHECK(gpuended_text(&e, text, 1) <= 1 && text[0] == '\0');
}

int main(void) {
    KTEST_RUN(test_nothing_ended);
    KTEST_RUN(test_a_run_of_causes_is_one_event);
    KTEST_RUN(test_a_bystander_is_no_cause);
    KTEST_RUN(test_a_fault_says_where);
    KTEST_RUN(test_little_room_and_missing_words);
    return ktest_failures();
}
