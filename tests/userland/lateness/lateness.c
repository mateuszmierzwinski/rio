/* lateness: how late a thread that sleeps 10 ms at a time is woken, and how
 * long one system call that needs the kernel then takes, while the machine is
 * busy with something else. `lateness [seconds] [rr-priority]`: with a
 * priority it asks for SCHED_RR first, as a display server would.
 *
 * It prints the worst and the counts over 5, 20, 50 and 100 ms for each. A
 * pointer that moves needs both under a frame (16.7 ms). */
#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define PERIOD_NS 10000000ll

struct tally {
    const char *what;
    int64_t worst_ns, total_ns;
    uint32_t n, over[4];
};

static const int64_t limits_ns[4] = {5000000ll, 20000000ll, 50000000ll, 100000000ll};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void count(struct tally *t, int64_t ns) {
    t->n++;
    t->total_ns += ns;
    t->worst_ns = ns > t->worst_ns ? ns : t->worst_ns;
    for (int i = 0; i < 4; i++) {
        t->over[i] += ns > limits_ns[i] ? 1u : 0u;
    }
}

static void say(const struct tally *t) {
    printf("%s: n %u avg_us %lld worst_us %lld over_5ms %u over_20ms %u over_50ms %u over_100ms %u\n", t->what, t->n,
           (long long)(t->n != 0 ? t->total_ns / t->n / 1000 : 0), (long long)(t->worst_ns / 1000), t->over[0],
           t->over[1], t->over[2], t->over[3]);
}

static void sleep_until(int64_t at_ns) {
    struct timespec t = {at_ns / 1000000000ll, at_ns % 1000000000ll};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) != 0) {
    }
}

int main(int argc, char **argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 10;
    int priority = argc > 2 ? atoi(argv[2]) : 0;
    struct tally wake = {.what = "wake"}, call = {.what = "call"};
    int64_t next, end;
    /* The call itself: musl's sched_setscheduler answers ENOSYS without asking. */
    if (priority > 0 && syscall(SYS_sched_setscheduler, 0, SCHED_RR, &(struct sched_param){.sched_priority = priority}) != 0) {
        perror("sched_setscheduler");
        return 1;
    }
    next = now_ns() + PERIOD_NS;
    end = next + (int64_t)seconds * 1000000000ll;
    while (next < end) {
        int64_t woke, called;
        sleep_until(next);
        woke = now_ns();
        (void)kill(getpid(), 0); /* a call that takes the kernel's lock and does nothing else */
        called = now_ns();
        count(&wake, woke - next);
        count(&call, called - woke);
        next = (woke > next ? woke : next) + PERIOD_NS;
    }
    say(&wake);
    say(&call);
    return 0;
}
