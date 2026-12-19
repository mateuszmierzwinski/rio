// SPDX-License-Identifier: MIT
//
// A library dyn_test is linked with: a constructor, data with a relocation
// in it, and a thread-local variable.
int linked_constructed;
static int target = 41;
int *linked_pointer = &target;
__thread int linked_tls = 1000;

__attribute__((constructor)) static void construct(void)
{
	linked_constructed++;
}

int linked_add(int a)
{
	return a + *linked_pointer + 1;
}

int linked_tls_next(void)
{
	return ++linked_tls;
}
