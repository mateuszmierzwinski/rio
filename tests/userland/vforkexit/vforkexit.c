/* vforkexit — a process ends (or execs) while a vfork child still borrows
 * its page tables.
 *
 *   vforkexit [rounds]        (default 300; odd rounds end by exec)
 *
 * Each round forks a victim. In the victim one thread makes a vfork child
 * (clone with CLONE_VM | CLONE_VFORK, as Go's runtime does) that touches
 * fresh pages for 30 ms and exits; the victim's main thread meanwhile ends
 * the whole process after 5 ms, by exit_group or by running /bin/true. The
 * child's page faults then walk tables its parent may have freed. Prints
 * PASS when every round's victim was reaped; on a kernel that frees the
 * tables under the child the machine hangs instead. */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FRESH_PAGES 2048u
#define PAGE 4096u

static volatile char fresh[FRESH_PAGES * PAGE]; /* untouched until the child writes it */

static long long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000ll + t.tv_nsec / 1000000;
}

/* The borrower: nothing but stores into pages nobody touched yet, each a
 * fault, until 30 ms have passed. */
static void borrow_for_a_while(void) {
    long long until = now_ms() + 30;
    for (unsigned i = 0; now_ms() < until; i = (i + 1u) % FRESH_PAGES) {
        fresh[i * PAGE] = 1;
    }
}

static void *fork_a_borrower(void *unused) {
    (void)unused;
    if (syscall(SYS_clone, CLONE_VM | CLONE_VFORK | SIGCHLD, 0, 0, 0, 0) == 0) {
        borrow_for_a_while();
        syscall(SYS_exit, 0);
    }
    return NULL;
}

/* The victim: the process whose tables are borrowed, ended 5 ms later. */
static void victim(int by_exec) {
    pthread_t t;
    if (pthread_create(&t, NULL, fork_a_borrower, NULL) != 0) {
        _exit(2);
    }
    usleep(5000);
    if (by_exec) {
        execl("/bin/true", "/bin/true", (char *)NULL);
    }
    _exit(0);
}

int main(int argc, char **argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 300, failed = 0;
    for (int i = 0; i < rounds; i++) {
        int status = 0;
        pid_t pid = fork();
        if (pid == 0) {
            victim(i % 2);
        }
        if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            failed++;
        }
    }
    usleep(100000); /* the last borrowers, orphans by now, finish */
    printf("vforkexit: %s (%d rounds, %d failed)\n", failed == 0 ? "PASS" : "FAIL", rounds, failed);
    return failed != 0;
}
