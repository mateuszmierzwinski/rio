/* The /proc paths of threads (core/taskpath.h). */
#include "core/taskpath.h"

#include <stdbool.h>

#include "ktest.h"

static bool is(const char *path, enum task_part part, uint32_t pid, uint32_t tid) {
    struct task_path p = taskpath_parse(path);
    return p.part == part && p.pid == pid && p.tid == tid;
}

static void the_four_shapes(void) {
    KTEST_CHECK(is("/proc/self/task", TASK_LIST, 0, 0));
    KTEST_CHECK(is("/proc/7/task/12", TASK_THREAD, 7, 12));
    KTEST_CHECK(is("/proc/self/task/12/comm", TASK_COMM, 0, 12));
    KTEST_CHECK(is("/proc/7/task/7/comm", TASK_COMM, 7, 7));
    KTEST_CHECK(is("/proc/self/comm", TASK_COMM, 0, 0) && is("/proc/42/comm", TASK_COMM, 42, 0));
}

static void near_misses_are_none(void) {
    static const char *const no[] = {
        "", "/", "/proc", "/proc/", "/proc/self", "/proc/7", "/proc/selfish/comm", "/proc/self/taskx",
        "/proc/self/task/", "/proc/self/task//comm", "/proc/self/task/12/", "/proc/self/task/12/commx",
        "/proc/self/task/12/comm/x", "/proc/self/task/012/comm", "/proc/self/task/0/comm",
        "/proc/self/task/-1/comm", "/proc/self/task/self/comm", "/proc/0/comm", "/proc/self/task/12x",
        "/proc/self/task/99999999999999999999/comm", "/sys/self/comm", "proc/self/comm"};
    for (uint32_t i = 0; i < sizeof no / sizeof no[0]; i++) {
        KTEST_CHECK(is(no[i], TASK_NONE, 0, 0));
    }
}

int main(void) {
    KTEST_RUN(the_four_shapes);
    KTEST_RUN(near_misses_are_none);
    return ktest_failures();
}
