// SPDX-License-Identifier: MIT
//
// A library dyn_test opens with dlopen: built with RELRO, a constructor, a
// destructor that reports through the program, and thread-local storage a
// running thread must get too.
extern int opened_closed; /* the program's */

int opened_constructed;
static int secret = 7;
int *const opened_relro = &secret; /* relocated once, then read-only */
__thread int opened_tls = 5;
__thread char opened_zero[6000];

__attribute__((constructor)) static void construct(void)
{
	opened_constructed = 1;
}

__attribute__((destructor)) static void destruct(void)
{
	opened_closed++;
}

int opened_tls_add(int n)
{
	opened_tls += n;
	for (unsigned i = 0; i < sizeof opened_zero; i++) {
		if (opened_zero[i] != 0) {
			return -1;
		}
	}
	return opened_tls;
}

const void *opened_relro_at(void)
{
	return &opened_relro;
}
