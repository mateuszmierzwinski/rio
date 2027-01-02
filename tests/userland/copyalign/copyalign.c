// copyalign: what the kernel copies into and out of a program's memory arrives whole at every alignment of
// the program's buffer (RIO's kernel moves words, and puts each word together from two when the two ends
// are not aligned alike; a byte lost or doubled at an end would show here). The same binary runs on Linux.
//
//   copyalign <a directory to make a file in>
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SPAN 12288u
static unsigned char pattern[SPAN], room[SPAN + 64u], back[SPAN + 64u];
static unsigned failures;

static void check(int ok, const char *what, unsigned d, unsigned s, unsigned n)
{
	if (!ok && failures++ < 8)
		printf("BAD  %s: buffer at +%u, file at +%u, %u bytes\n", what, d, s, n);
}

// Reads n bytes at file offset s into a buffer that begins d bytes past a word's boundary.
static void read_at(int fd, unsigned d, unsigned s, unsigned n)
{
	memset(room, 0xee, sizeof room);
	ssize_t got = pread(fd, room + 16u + d, n, s);
	int ok = got == (ssize_t)n && memcmp(room + 16u + d, pattern + s, n) == 0;
	for (unsigned i = 0; ok && i < 16u + d; i++)
		ok = room[i] == 0xee;
	for (unsigned i = 16u + d + n; ok && i < 16u + d + n + 24u; i++)
		ok = room[i] == 0xee;
	check(ok, "read", d, s, n);
}

// Writes n bytes from a buffer that begins d bytes past a word's boundary to file offset s, and reads them back.
static void write_at(int fd, unsigned d, unsigned s, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		room[16u + d + i] = (unsigned char)(i * 7u + d + s + 1u);
	int ok = pwrite(fd, room + 16u + d, n, s) == (ssize_t)n && pread(fd, back, n, s) == (ssize_t)n &&
		 memcmp(back, room + 16u + d, n) == 0;
	check(ok, "write", d, s, n);
}

// The same through a pipe: bytes copied in from one alignment and out to another.
static void through_a_pipe(unsigned d, unsigned e, unsigned n)
{
	int p[2];
	if (pipe(p) != 0)
		return;
	memset(back, 0xdd, sizeof back);
	int ok = write(p[1], pattern + d, n) == (ssize_t)n && read(p[0], back + 16u + e, n) == (ssize_t)n &&
		 memcmp(back + 16u + e, pattern + d, n) == 0 && back[15u + e] == 0xdd && back[16u + e + n] == 0xdd;
	check(ok, "pipe", d, e, n);
	close(p[0]);
	close(p[1]);
}

int main(int argc, char **argv)
{
	static const unsigned lengths[] = {0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 47, 63, 64, 65, 127, 129, 511, 4095, 4096, 4097, 8191};
	char path[300];
	snprintf(path, sizeof path, "%s/copyalign.tmp", argc > 1 ? argv[1] : "/tmp");
	for (unsigned i = 0; i < SPAN; i++)
		pattern[i] = (unsigned char)(i ^ (i >> 8) ^ 0x5a);
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0 || write(fd, pattern, SPAN) != (ssize_t)SPAN) {
		printf("copyalign: cannot make %s\n", path);
		return 2;
	}
	for (unsigned d = 0; d < 9u; d++)
		for (unsigned s = 0; s < 9u; s++)
			for (unsigned k = 0; k < sizeof lengths / sizeof lengths[0]; k++) {
				read_at(fd, d, s, lengths[k]);
				if (lengths[k] <= 2048u) /* a pipe holds so much with nobody reading */
					through_a_pipe(s, d, lengths[k]);
			}
	for (unsigned d = 0; d < 9u; d++)
		for (unsigned s = 0; s < 9u; s++)
			for (unsigned k = 0; k < sizeof lengths / sizeof lengths[0]; k++)
				write_at(fd, d, s, lengths[k]);
	close(fd);
	unlink(path);
	printf(failures == 0 ? "copyalign: all ok\n" : "copyalign: %u FAILED\n", failures);
	return failures != 0;
}
