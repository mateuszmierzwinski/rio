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

/* Whether /proc/diskctl has `text` in it. */
static int state_says(const char *text)
{
	static char state[1024];
	int fd = open("/proc/diskctl", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, state, sizeof state - 1);

	if (fd >= 0)
		close(fd);
	state[n < 0 ? 0 : n] = '\0';
	snprintf(caches, sizeof caches, "%s", state);
	return strstr(state, text) != NULL;
}

/* Scan and repair (plan K10.10): both kinds of volume are found sound,
 * mounted or not, with the progress at its end and a report; the root is
 * scanned and never repaired. */
static void scan_and_repair(void)
{
	done("the FAT volume is scanned, not mounted", say("check sda2"));
	check_text("its report finds nothing", state_says("report vfat found 0: 2 files"), caches);
	check_text("and the progress reached its end", state_says("progress 1000 Done"), caches);
	done("and repaired, with nothing to repair", say("repair sda2"));
	done("the XFS volume is scanned", say("check sda1"));
	check_text("its report finds nothing", state_says("report xfs found 0: "), caches);
	check_rc("it mounts", mount("/dev/sda1", "/volumes/ONE", "xfs", 0, NULL), 0);
	done("and is repaired while mounted", say("repair sda1"));
	check_text("where it stays", listed("part sda1 sda 2048 1048576 xfs mounted /volumes/ONE"), listing);
	check_rc("it unmounts", umount("/volumes/ONE"), 0);
	done("the root is scanned where it is", say("check nvme0n1"));
	check_rc("but not repaired", say("repair nvme0n1"), -EPERM);
	check_rc("no such volume", say("check sdz9"), -ENOENT);
}

/* Writes `text` to the kernel's file at `path` and reads its answer into `caches`. */
static long asked(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY);
	long n = fd < 0 ? -1 : write(fd, text, strlen(text));

	if (fd >= 0)
		close(fd);
	fd = n > 0 ? open(path, O_RDONLY) : -1;
	n = fd < 0 ? -1 : read(fd, caches, sizeof caches - 1);
	if (fd >= 0)
		close(fd);
	caches[n < 0 ? 0 : n] = '\0';
	return n;
}

/* A file that says how large it will be lies in one run though holes of
 * the size of its pieces are free before it (plan K10.11): between.bin goes,
 * leaving six holes of sixteen blocks, and a copy of 96 blocks written
 * piece by piece would fill them one after another without the word. */
static void hinted_copy(void)
{
	static char piece[65536];
	int fd, runs = 0;

	check_rc("the file between goes, leaving holes", unlink("/volumes/ONE/between.bin"), 0);
	sync();
	fd = open("/volumes/ONE/copy.bin", O_CREAT | O_EXCL | O_WRONLY, 0644);
	check_rc("a new file says how large it will be", fallocate(fd, 1 /* FALLOC_FL_KEEP_SIZE */, 0, 6 * (long)sizeof piece), 0);
	for (int i = 0; fd >= 0 && i < 6; i++) {
		memset(piece, 'A' + i, sizeof piece);
		(void)write(fd, piece, sizeof piece);
		(void)fsync(fd);
	}
	close(fd);
	check_that("its runs are told", asked("/proc/fileruns", "/volumes/ONE/copy.bin") > 0, 0);
	(void)sscanf(caches, "runs %d", &runs);
	check_text("it lies in one", runs == 1, caches);
}

/* What a defragmenter draws from (plan K10.11): a file written in pieces
 * between another's lies in several runs, one written at once in one; the
 * volume's map has a digit for each part asked for, the first of them used. */
static void the_map_and_the_runs(void)
{
	static char piece[65536];
	int a, b, runs = 0, cells = 0;
	unsigned long long blocks = 0;

	check_rc("the XFS volume mounts", mount("/dev/sda1", "/volumes/ONE", "xfs", 0, NULL), 0);
	a = open("/volumes/ONE/pieces.bin", O_CREAT | O_WRONLY | O_TRUNC, 0644);
	b = open("/volumes/ONE/between.bin", O_CREAT | O_WRONLY | O_TRUNC, 0644);
	for (int i = 0; a >= 0 && b >= 0 && i < 6; i++) {
		memset(piece, 'a' + i, sizeof piece);
		(void)write(a, piece, sizeof piece);
		(void)fsync(a);
		(void)write(b, piece, sizeof piece);
		(void)fsync(b);
	}
	close(a);
	close(b);
	check_that("a file's runs are told", asked("/proc/fileruns", "/volumes/ONE/pieces.bin") > 0, 0);
	(void)sscanf(caches, "runs %d blocks %llu", &runs, &blocks);
	check_text("it lies in several", runs >= 2 && blocks == 131072ull, caches);
	check_that("the one made at once", asked("/proc/fileruns", "/volumes/ONE/big.bin") > 0, 0);
	(void)sscanf(caches, "runs %d", &runs);
	check_text("lies in few", runs >= 1 && runs <= 3, caches);
	check_that("a folder has none", asked("/proc/fileruns", "/volumes/ONE") > 0 && strncmp(caches, "error", 5) == 0, 0);
	check_that("the volume's map is told", asked("/proc/diskmap", "64 /volumes/ONE") > 0, 0);
	(void)sscanf(caches, "blocks %llu cells %d", &blocks, &cells);
	check_text("a digit for each part", cells == 64 && blocks == 131072ull && strlen(strchr(caches, '\n') + 1) == 65, caches);
	check_text("its first part in use, its last free", strchr(caches, '\n')[1] != '0' && strchr(caches, '\n')[64] == '0', caches);
	hinted_copy();
	check_rc("it unmounts", umount("/volumes/ONE"), 0);
}

int main(void)
{
	check_start();
	what_is_refused();
	one_partition_of_xfs();
	two_partitions();
	both_volumes_at_once();
	scan_and_repair();
	the_map_and_the_runs();
	sync();
	return check_result("disktool");
}
