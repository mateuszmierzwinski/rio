// SPDX-License-Identifier: MIT
//
// B3: a dynamic program's view of how it was started and of its libraries:
// the auxiliary vector, relocation and constructors, thread-local storage
// across threads, dlopen and dlclose, RELRO, and starting another program
// the same way.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

extern int linked_constructed;
extern int *linked_pointer;
extern __thread int linked_tls;
int linked_add(int a);
int linked_tls_next(void);
extern void _start(void);

int opened_closed; /* counted by libdynopened.so's destructor */

static sigjmp_buf back;

static void on_fault(int signo)
{
	siglongjmp(back, signo);
}

static void check_auxv(char **argv)
{
	const Elf64_Phdr *ph = (const Elf64_Phdr *)getauxval(AT_PHDR);
	const unsigned char *base = (const unsigned char *)getauxval(AT_BASE);
	const unsigned char *rnd = (const unsigned char *)getauxval(AT_RANDOM);
	int interps = 0, spread = 0;
	for (unsigned long i = 0; i < getauxval(AT_PHNUM); i++) {
		interps += ph[i].p_type == PT_INTERP;
	}
	check_rc("auxv-phdr-is-the-programs", interps, 1);
	check_rc("auxv-phent", (long)getauxval(AT_PHENT), sizeof(Elf64_Phdr));
	check_that("auxv-entry", getauxval(AT_ENTRY) == (unsigned long)_start, 0);
	check_that("auxv-base-is-the-loader", base != NULL && memcmp(base, ELFMAG, SELFMAG) == 0, 0);
	check_rc("auxv-pagesz", (long)getauxval(AT_PAGESZ), 4096);
	check_that("auxv-hwcap-has-imafdc", (getauxval(AT_HWCAP) & 0x112d) == 0x112d, (long)getauxval(AT_HWCAP));
	check_rc("auxv-clktck", (long)getauxval(AT_CLKTCK), 100);
	check_that("auxv-ids", getauxval(AT_UID) == getuid() && getauxval(AT_EUID) == geteuid() && getauxval(AT_GID) == getgid() && getauxval(AT_EGID) == getegid(), (long)getauxval(AT_UID));
	check_rc("auxv-secure", (long)getauxval(AT_SECURE), 0);
	check_that("auxv-execfn", getauxval(AT_EXECFN) != 0 && argv[0] != NULL, 0);
	for (int i = 1; i < 16; i++) {
		spread += rnd[i] != rnd[0];
	}
	check_that("auxv-random", spread > 8, spread);
}

static void check_linked(void)
{
	static int data = 5;
	static int *const relocated = &data;
	check_rc("constructor-ran-once", linked_constructed, 1);
	check_rc("call-into-the-library", linked_add(8), 50);
	*linked_pointer = 1;
	check_rc("shared-data-is-shared", linked_add(8), 10);
	check_rc("own-relocation", *relocated, 5);
	check_rc("library-tls-starts", linked_tls, 1000);
	check_rc("library-tls-is-one-variable", linked_tls_next() == linked_tls, 1);
	Dl_info info;
	check_that("dladdr", dladdr((void *)linked_add, &info) != 0 && strcmp(info.dli_sname, "linked_add") == 0, 0);
}

static int count_object(struct dl_phdr_info *info, size_t size, void *arg)
{
	(void)size;
	*(int *)arg += info->dlpi_phnum > 0;
	return 0;
}

/* Waits for the library the program opens while it already runs, then uses
 * its thread-local storage for the first time. */
static pthread_barrier_t opened;
static int (*tls_add)(int);

static void *uses_tls(void *arg)
{
	long n = (long)arg, good;
	good = linked_tls == 1000;
	for (int i = 0; i < 100; i++) {
		linked_tls_next();
	}
	good = good && linked_tls == 1100;
	pthread_barrier_wait(&opened);
	pthread_barrier_wait(&opened);
	good = good && tls_add((int)n) == 5 + n;
	usleep(1000);
	good = good && tls_add(1) == 6 + n;
	return (void *)good;
}

static void check_relro(void *lib)
{
	const void *(*at)(void) = (const void *(*)(void))dlsym(lib, "opened_relro_at");
	int *volatile *where = (int *volatile *)(unsigned long)at();
	check_rc("relro-relocated", **where, 7);
	int signo = sigsetjmp(back, 1);
	if (signo == 0) {
		*where = NULL;
	}
	check_rc("relro-is-read-only", signo, SIGSEGV);
}

static void check_dlopen(void)
{
	enum { THREADS = 4 };
	pthread_t t[THREADS];
	void *good;
	long all = 1;
	int before = 0, after = 0;
	pthread_barrier_init(&opened, NULL, THREADS + 1);
	for (long i = 0; i < THREADS; i++) {
		pthread_create(&t[i], NULL, uses_tls, (void *)(i + 10));
	}
	pthread_barrier_wait(&opened);
	dl_iterate_phdr(count_object, &before);
	void *lib = dlopen("libdynopened.so", RTLD_NOW);
	check_text("dlopen", lib != NULL, lib != NULL ? "" : dlerror());
	if (lib == NULL) {
		exit(check_result("dynamic"));
	}
	dl_iterate_phdr(count_object, &after);
	check_rc("dl-iterate-sees-it", after - before, 1);
	check_rc("opened-constructor", *(int *)dlsym(lib, "opened_constructed"), 1);
	tls_add = (int (*)(int))dlsym(lib, "opened_tls_add");
	pthread_barrier_wait(&opened);
	check_rc("opened-tls-here", tls_add(100), 105);
	for (int i = 0; i < THREADS; i++) {
		pthread_join(t[i], &good);
		all = all && good != NULL;
	}
	check_rc("opened-tls-in-running-threads", all, 1);
	check_relro(lib);
	check_rc("dlsym-missing", dlsym(lib, "no_such_name") == NULL, 1);
	check_rc("dlopen-twice-is-one", dlopen("libdynopened.so", RTLD_NOW) == lib, 1);
	check_rc("dlopen-missing", dlopen("libnothere.so", RTLD_NOW) == NULL, 1);
	check_rc("dlclose", dlclose(lib), 0);
}

/* The program again, by execve, as another process would start it. */
static void check_exec(char **argv)
{
	int status = -1;
	pid_t child = fork();
	if (child == 0) {
		execl(argv[0], argv[0], "again", (char *)NULL);
		_exit(99);
	}
	waitpid(child, &status, 0);
	check_rc("exec-of-a-dynamic-program", WIFEXITED(status) ? WEXITSTATUS(status) : -status, 42);
}

int main(int argc, char **argv)
{
	struct sigaction sa = {.sa_handler = on_fault};
	if (argc > 1) {
		check_rc("again-constructed", linked_constructed, 1);
		check_rc("again-data-is-fresh", linked_add(0), 42);
		check_rc("again-argv", argc == 2 && strcmp(argv[1], "again") == 0, 1);
		return check_failures == 0 ? 42 : 1;
	}
	check_start();
	sigaction(SIGSEGV, &sa, NULL);
	check_auxv(argv);
	check_linked();
	check_dlopen();
	check_exec(argv);
	return check_result("dynamic");
}
