// SPDX-License-Identifier: MIT
//
// B1.3: the smallest musl C program, linked static. It prints a line and the
// result of a libc call that needs the kernel (getpid), and exits 0.
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	printf("hello from musl C (pid %d)\n", (int)getpid());
	return 0;
}
