// SPDX-License-Identifier: MIT
//
// /proc/disks and /proc/diskctl (plan K10.7) from a program's side, on an
// empty 1 GiB USB stick: what the system stands on is refused, the stick is
// given a table and a filesystem of each kind, each is mounted and written
// to, and a mounted volume is refused in its turn. The script that runs
// this (kernel/test/disktool_qemu_test.sh) then has the host's tools judge
// what is on the stick.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

static char listing[4096];

/* Writes one command; the bytes taken, or the error as a negative number. */
static long say(const char *line)
{
	int fd = open("/proc/diskctl", O_WRONLY);
	long rc = fd < 0 ? -1 : write(fd, line, strlen(line));
	long have = rc == -1 ? -errno : rc;

	if (fd >= 0)
		close(fd);
	return have;
}

/* Whether /proc/disks has a line starting with `line`. */
static int listed(const char *line)
{
	int fd = open("/proc/disks", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, listing + 1, sizeof listing - 2);
	char start[160];

	if (fd >= 0)
		close(fd);
	listing[0] = '\n';
	listing[n < 0 ? 1 : n + 1] = '\0';
	snprintf(start, sizeof start, "\n%s", line);
	return strstr(listing, start) != NULL;
}

static void done(const char *name, long rc)
{
	check_that(name, rc > 0, rc);
}

/* Mounts a volume, writes a file to it, reads it back and unmounts. */
static void mount_and_write(const char *volume, const char *fstype, const char *words)
{
	char source[32], format[48], buf[64] = {0};
	const char *at = "/volumes/TESTED", *path = "/volumes/TESTED/hello.txt";
	int fd;

	snprintf(source, sizeof source, "/dev/%s", volume);
	check_rc("it mounts", mount(source, at, fstype, 0, NULL), 0);
	snprintf(format, sizeof format, "format %s xfs", volume);
	check_rc("mounted, it may not be formatted", say(format), -EBUSY);
	check_rc("nor its disk's table replaced", say("table sda gpt"), -EBUSY);
	fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	check_that("a file is made on it", fd >= 0, fd < 0 ? -errno : 0);
	check_rc("and written", write(fd, words, strlen(words)), (long)strlen(words));
	check_rc("and made durable", fsync(fd), 0);
	close(fd);
	fd = open(path, O_RDONLY);
	check_rc("and read back", read(fd, buf, sizeof buf - 1), (long)strlen(words));
	check_text("with what was written", strcmp(buf, words) == 0, buf);
	close(fd);
	check_rc("it unmounts", umount(at), 0);
}

static void what_is_refused(void)
{
	check_text("the stick is listed, without a table",
		   listed("disk sda usb 1073741824 512 none removable"), listing);
	check_text("the root's disk is the system's", listed("disk nvme0n1 nvme 314572800 512 none system"),
		   listing);
	check_rc("the root may not be formatted", say("format nvme0n1 xfs X"), -EPERM);
	check_rc("nor its disk given a table", say("table nvme0n1 gpt"), -EPERM);
	check_rc("no such disk", say("table sdz gpt"), -ENOENT);
	check_rc("no such volume", say("format sda7 xfs"), -ENOENT);
	check_rc("not a command", say("erase sda"), -EINVAL);
	check_rc("a partition past the disk's end", say("table sda gpt 2048+9999999999:x"), -EINVAL);
}

static void one_partition_of_xfs(void)
{
	done("a GPT with one partition", say("table sda gpt\n"));
	check_text("the partition is listed", listed("part sda1 sda 2048 2093056 unknown - - -"), listing);
	check_text("and the table", listed("disk sda usb 1073741824 512 gpt removable"), listing);
	done("XFS made on it", say("format sda1 xfs STICK\n"));
	check_text("it is listed as XFS", listed("part sda1 sda 2048 2093056 xfs - - STICK"), listing);
	mount_and_write("sda1", "xfs", "hello from RIO, on XFS\n");
}

/* A DOS table of two: the first where it was and half as long, the second FAT. */
static void two_partitions(void)
{
	done("a DOS table with two partitions", say("table sda dos 2048+1048576:x 1050624+1044480:f"));
	check_text("the table is DOS now", listed("disk sda usb 1073741824 512 dos removable"), listing);
	check_text("the second is listed", listed("part sda2 sda 1050624 1044480 "), listing);
	done("FAT made on the second", say("format sda2 vfat FATPART"));
	check_text("it is listed as FAT", listed("part sda2 sda 1050624 1044480 vfat - - FATPART"), listing);
	mount_and_write("sda2", "vfat", "hello from RIO, on FAT\n");
	done("XFS made on the first again", say("format sda1 xfs FIRST"));
	check_text("it is listed", listed("part sda1 sda 2048 1048576 xfs - - FIRST"), listing);
	mount_and_write("sda1", "xfs", "hello again, on XFS\n");
}

#define BIG_BYTES (24u * 1024u * 1024u) /* above the 16 MiB a mount without ranged reads can open */
#define PIECE 65536u

struct writer {
	const char *path;
	unsigned char seed;
	long result; /* 0, or the negative of where it went wrong */
};

static unsigned char patterned(unsigned char seed, unsigned int at)
{
	return (unsigned char)(seed + at * 31u + (at >> 13));
}

/* One pass over the file: written when `writing`, else read and compared. */
static long pass(const struct writer *w, int writing)
{
	static __thread unsigned char piece[PIECE], back[PIECE];
	int fd = open(w->path, writing ? O_CREAT | O_WRONLY | O_TRUNC : O_RDONLY, 0644);
	long bad = fd < 0 ? -1 : 0;

	for (unsigned int at = 0; bad == 0 && at < BIG_BYTES; at += PIECE) {
		for (unsigned int i = 0; i < PIECE; i++)
			piece[i] = patterned(w->seed, at + i);
		if (writing)
			bad = write(fd, piece, PIECE) == (long)PIECE ? 0 : -2;
		else
			bad = read(fd, back, PIECE) == (long)PIECE && memcmp(piece, back, PIECE) == 0 ? 0 : -3;
	}
	if (fd >= 0 && writing && bad == 0)
		bad = fsync(fd) == 0 ? 0 : -4;
	if (fd >= 0)
		close(fd);
	return bad;
}

static void *write_then_read(void *arg)
{
	struct writer *w = arg;

	w->result = pass(w, 1);
	w->result = w->result != 0 ? w->result : pass(w, 0);
	return NULL;
}

static char caches[1024];

/* Whether /proc/volumecaches says the FAT volume moved blocks straight to
 * the device: its file's data, which must not go block by block through a
 * cache of sixteen (each one read, written into, and written back). */
static int fat_went_direct(void)
{
	int fd = open("/proc/volumecaches", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, caches, sizeof caches - 1);
	const char *line, *direct;

	if (fd >= 0)
		close(fd);
	caches[n < 0 ? 0 : n] = '\0';
	line = strstr(caches, "/volumes/TWO ");
	direct = line != NULL ? strstr(line, " direct ") : NULL;
	return direct != NULL && atol(direct + 8) >= (long)(BIG_BYTES / 4096u);
}

/* Both volumes of the one stick mounted and written at the same moment by
 * two threads, a file each that no whole-file read could open. On the board
 * (2026-12-29) this interleaved two commands' steps and the stick stopped
 * answering; and a FAT file above 16 MiB could not be read at all. */
static void both_volumes_at_once(void)
{
	struct writer one = {"/volumes/ONE/big.bin", 7, 0}, two = {"/volumes/TWO/BIG.BIN", 99, 0};
	pthread_t a, b;

	check_rc("the XFS volume mounts", mount("/dev/sda1", "/volumes/ONE", "xfs", 0, NULL), 0);
	check_rc("and the FAT one beside it", mount("/dev/sda2", "/volumes/TWO", "vfat", 0, NULL), 0);
	pthread_create(&a, NULL, write_then_read, &one);
	pthread_create(&b, NULL, write_then_read, &two);
	pthread_join(a, NULL);
	pthread_join(b, NULL);
	check_rc("24 MiB written and read back on XFS, beside the other", one.result, 0);
	check_rc("24 MiB written and read back on FAT, beside the other", two.result, 0);
	check_text("FAT's whole blocks went past its cache", fat_went_direct(), caches);
	check_rc("the first unmounts", umount("/volumes/ONE"), 0);
	check_rc("the second unmounts", umount("/volumes/TWO"), 0);
}

int main(void)
{
	check_start();
	what_is_refused();
	one_partition_of_xfs();
	two_partitions();
	both_volumes_at_once();
	sync();
	return check_result("disktool");
}
