// SPDX-License-Identifier: MIT
//
// A load of file operations that never ends: directories and files made,
// written (small and large), renamed over each other, cut, synced now and
// then, and removed. Something is always half done, which is what a power
// cut is supposed to find. It says nothing and checks nothing: what the
// disk is afterwards is for the next boot and xfs_repair to say.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DIR "/churn"

static char block[65536];

static void put(const char *path, long bytes)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	for (long done = 0; fd >= 0 && done < bytes; done += sizeof block)
		write(fd, block, bytes - done < (long)sizeof block ? (unsigned long)(bytes - done) : sizeof block);
	close(fd);
}

static void one_round(unsigned round)
{
	char a[96], b[96], dir[64];
	snprintf(dir, sizeof dir, DIR "/d%u", round % 7);
	mkdir(dir, 0755);
	for (unsigned i = 0; i < 24; i++) {
		snprintf(a, sizeof a, "%s/f%u", dir, i);
		put(a, (long)((round * 7919u + i * 104729u) % 300000u));
	}
	for (unsigned i = 0; i < 24; i += 3) {
		snprintf(a, sizeof a, "%s/f%u", dir, i);
		snprintf(b, sizeof b, "%s/f%u", dir, i + 1);
		rename(a, b);
	}
	for (unsigned i = 2; i < 24; i += 4) {
		snprintf(a, sizeof a, "%s/f%u", dir, i);
		truncate(a, (long)(i * 100u));
	}
	if (round % 5 == 0)
		sync();
	for (unsigned i = 0; i < 24; i += 2) {
		snprintf(a, sizeof a, "%s/f%u", dir, i);
		unlink(a);
	}
	if (round % 3 == 0) {
		for (unsigned i = 1; i < 24; i += 2) {
			snprintf(a, sizeof a, "%s/f%u", dir, i);
			unlink(a);
		}
		rmdir(dir);
	}
}

int main(void)
{
	memset(block, 'c', sizeof block);
	mkdir(DIR, 0755);
	for (unsigned round = 0;; round++)
		one_round(round);
}
