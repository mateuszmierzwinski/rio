// SPDX-License-Identifier: MIT
//
// The vDSO's clock, found the way a C library finds it (the object's
// program headers, its dynamic section, the SysV hash table's symbols, the
// version definitions) and held against the system call: the same time for
// every clock, going forward, from four threads at once, and the system
// call's answer for a clock it does not keep itself.
#define _GNU_SOURCE
#include <elf.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#ifdef __x86_64__
#define VERSION "LINUX_2.6"
#else
#define VERSION "LINUX_4.15"
#endif
#define ROUNDS 100000

typedef long (*gettime_fn)(long, struct timespec *);

static gettime_fn vdso_gettime;

/* version_is says whether version index `want` of the object is named so. */
static int version_is(const Elf64_Verdef *def, int want, const char *name, const char *strings)
{
	for (want &= 0x7fff;; def = (const void *)((const char *)def + def->vd_next)) {
		if (!(def->vd_flags & VER_FLG_BASE) && (def->vd_ndx & 0x7fff) == want)
			break;
		if (def->vd_next == 0)
			return 0;
	}
	return !strcmp(name, strings + ((const Elf64_Verdaux *)((const char *)def + def->vd_aux))->vda_name);
}

/* find looks a function up in the object at eh, as musl's __vdsosym does. */
static void *find(const Elf64_Ehdr *eh, const char *name, const char *version)
{
	const Elf64_Phdr *ph = (const void *)((const char *)eh + eh->e_phoff);
	const Elf64_Dyn *dyn = NULL;
	const char *strings = NULL, *base = NULL;
	const Elf64_Sym *syms = NULL;
	const uint32_t *hash = NULL;
	const uint16_t *versym = NULL;
	const Elf64_Verdef *verdef = NULL;
	for (int i = 0; i < eh->e_phnum; i++) {
		if (ph[i].p_type == PT_LOAD && base == NULL)
			base = (const char *)eh + ph[i].p_offset - ph[i].p_vaddr;
		if (ph[i].p_type == PT_DYNAMIC)
			dyn = (const void *)((const char *)eh + ph[i].p_offset);
	}
	for (; dyn != NULL && base != NULL && dyn->d_tag != DT_NULL; dyn++) {
		const void *at = base + dyn->d_un.d_ptr;
		strings = dyn->d_tag == DT_STRTAB ? at : strings;
		syms = dyn->d_tag == DT_SYMTAB ? at : syms;
		hash = dyn->d_tag == DT_HASH ? at : hash;
		versym = dyn->d_tag == DT_VERSYM ? at : versym;
		verdef = dyn->d_tag == DT_VERDEF ? at : verdef;
	}
	if (strings == NULL || syms == NULL || hash == NULL || verdef == NULL || versym == NULL)
		return NULL;
	for (uint32_t i = 0; i < hash[1]; i++) {
		if (ELF64_ST_TYPE(syms[i].st_info) != STT_FUNC || syms[i].st_shndx == 0)
			continue;
		if (strcmp(name, strings + syms[i].st_name) == 0 && version_is(verdef, versym[i], version, strings))
			return (void *)(base + syms[i].st_value);
	}
	return NULL;
}

static int64_t ns_of(const struct timespec *t)
{
	return (int64_t)t->tv_sec * 1000000000LL + t->tv_nsec;
}

#define COARSE_NS 20000000LL /* how far behind a coarse clock may be: two beats of 10 ms */

/* agrees says whether the vDSO's reading of a clock lies between two of
 * the system call's taken round it. A coarse clock may be behind by what
 * it is coarse by, never ahead. */
static int agrees(long clock)
{
	struct timespec before, mine = {-1, -1}, after;
	int coarse = clock == CLOCK_REALTIME_COARSE || clock == CLOCK_MONOTONIC_COARSE;
	syscall(SYS_clock_gettime, clock, &before);
	if (vdso_gettime(clock, &mine) != 0 || mine.tv_nsec < 0 || mine.tv_nsec >= 1000000000L)
		return 0;
	syscall(SYS_clock_gettime, clock, &after);
	return ns_of(&before) - (coarse ? COARSE_NS : 0) <= ns_of(&mine) && ns_of(&mine) <= ns_of(&after);
}

/* A coarse clock, read while this thread does nothing but read it, still
 * moves (somebody keeps it), never goes back, and is never ahead of the
 * exact clock. */
static void check_the_coarse_clock(void)
{
	struct timespec a, b, exact;
	long forward = 1, behind = 1, moved;
	vdso_gettime(CLOCK_MONOTONIC_COARSE, &a);
	b = a;
	for (int i = 0; i < 3000000 && ns_of(&b) - ns_of(&a) < 3 * COARSE_NS; i++) {
		struct timespec now;
		vdso_gettime(CLOCK_MONOTONIC_COARSE, &now);
		vdso_gettime(CLOCK_MONOTONIC, &exact);
		forward &= ns_of(&now) >= ns_of(&b);
		behind &= ns_of(&now) <= ns_of(&exact);
		b = now;
	}
	moved = (long)(ns_of(&b) - ns_of(&a));
	check_that("coarse_moves_by_itself", moved >= 3 * COARSE_NS, moved);
	check_that("coarse_never_goes_back", forward, 0);
	check_that("coarse_never_ahead_of_exact", behind, 0);
}

static void *goes_forward(void *arg)
{
	struct timespec a, b;
	long clock = (long)arg, ok = 1;
	vdso_gettime(clock, &a);
	for (int i = 0; i < ROUNDS; i++) {
		vdso_gettime(clock, &b);
		ok &= ns_of(&b) >= ns_of(&a) && b.tv_nsec < 1000000000L;
		a = b;
	}
	return (void *)ok;
}

static void check_the_clock(void)
{
	static const long plain[] = {CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_MONOTONIC_RAW, CLOCK_REALTIME_COARSE,
				     CLOCK_MONOTONIC_COARSE, CLOCK_BOOTTIME};
	pthread_t t[4];
	struct timespec ts, libc;
	long all = 1;
	void *ok;
	for (unsigned i = 0; i < sizeof plain / sizeof plain[0]; i++)
		check_that("agrees_with_the_call", agrees(plain[i]), plain[i]);
	check_rc("a_cpu_clock_through_it", vdso_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts), 0);
	check_that("no_such_clock", vdso_gettime(1234, &ts) == -EINVAL, vdso_gettime(1234, &ts));
	for (long i = 0; i < 4; i++)
		pthread_create(&t[i], NULL, goes_forward, (void *)(i % 2));
	for (int i = 0; i < 4; i++) {
		pthread_join(t[i], &ok);
		all &= (long)ok;
	}
	check_that("four_threads_go_forward", all, 0);
	check_the_coarse_clock();
	clock_gettime(CLOCK_REALTIME, &libc); /* the C library's own way, whichever it took */
	vdso_gettime(CLOCK_REALTIME, &ts);
	check_that("the_library_agrees", ns_of(&ts) - ns_of(&libc) >= 0 && ns_of(&ts) - ns_of(&libc) < 100000000LL,
		   (long)(ns_of(&ts) - ns_of(&libc)));
}

static void say_what_a_call_costs(void)
{
	struct timespec a, b, t;
	clock_gettime(CLOCK_MONOTONIC, &a);
	for (int i = 0; i < ROUNDS; i++)
		vdso_gettime(CLOCK_MONOTONIC, &t);
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("# vdso: %ld ns a call\n", (long)((ns_of(&b) - ns_of(&a)) / ROUNDS));
	a = b;
	for (int i = 0; i < ROUNDS; i++)
		vdso_gettime(CLOCK_MONOTONIC_COARSE, &t);
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("# vdso, coarse: %ld ns a call\n", (long)((ns_of(&b) - ns_of(&a)) / ROUNDS));
	a = b;
	for (int i = 0; i < ROUNDS; i++)
		syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("# system call: %ld ns a call\n", (long)((ns_of(&b) - ns_of(&a)) / ROUNDS));
}

int main(void)
{
	const Elf64_Ehdr *eh = (const void *)getauxval(AT_SYSINFO_EHDR);
	check_start();
	check_that("the_kernel_names_one", eh != NULL, 0);
	if (eh != NULL) {
		check_that("it_is_an_elf_object", memcmp(eh->e_ident, ELFMAG, 4) == 0 && eh->e_type == ET_DYN, eh->e_type);
		check_that("no_such_function", find(eh, "__vdso_no_such", VERSION) == NULL, 0);
		check_that("no_such_version", find(eh, "__vdso_clock_gettime", "LINUX_0.0") == NULL, 0);
		vdso_gettime = (gettime_fn)find(eh, "__vdso_clock_gettime", VERSION);
	}
	check_that("clock_gettime_is_in_it", vdso_gettime != NULL, 0);
	if (vdso_gettime != NULL) {
		check_the_clock();
		say_what_a_call_costs();
	}
	return check_result("vdso");
}
