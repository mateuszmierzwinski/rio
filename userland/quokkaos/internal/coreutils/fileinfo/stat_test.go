package fileinfo

import (
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// statBench is /f (5 bytes, inode 3) with atime set, and the passwd and
// group files naming root.
func statBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "hello", 0o644)
	at := time.Date(2026, 12, 14, 8, 30, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/f", at, b.FS.Now)
	b.FS.WriteFile("/etc/passwd", "root:x:0:0:root:/root:/bin/sh\n", 0o644)
	b.FS.WriteFile("/etc/group", "root:x:0:\n", 0o644)
	_ = b.FS.Symlink("f", "/l")
	b.FS.WriteFile("/proc/mounts", "/dev/mmcblk1p4 / xfs rw 0 0\nproc /proc proc rw 0 0\n", 0o444)
	return b
}

func TestStatDefaultFormat(t *testing.T) {
	want := "  File: /f\n" +
		"  Size: 5         \tBlocks: 1          IO Block: 4096   regular file\n" +
		"Device: 0,0\tInode: 3           Links: 1\n" +
		"Access: (0644/-rw-r--r--)  Uid: (    0/    root)   Gid: (    0/    root)\n" +
		"Access: 2026-12-14 08:30:00.000000000 +0000\n" +
		"Modify: 2026-12-15 12:00:00.000000000 +0000\n" +
		"Change: 2026-12-15 12:00:00.000000000 +0000\n" +
		" Birth: -\n"
	expect(t, run(statBench(), "stat", "/f"), 0, want)
}

func TestStatLinkAndDereference(t *testing.T) {
	b := statBench()
	r := run(b, "stat", "/l")
	if !strings.HasPrefix(r.Out, "  File: /l -> f\n") || !strings.Contains(r.Out, "symbolic link\n") {
		t.Fatalf("%q", r.Out)
	}
	expect(t, run(b, "stat", "-L", "-c", "%F %s", "/l"), 0, "regular file 5\n")
	expect(t, run(b, "stat", "-c", "%N", "/l"), 0, "'/l' -> 'f'\n")
}

func TestStatFormatDirectives(t *testing.T) {
	b := statBench()
	expect(t, run(b, "stat", "-c", "%n|%s|%b|%B|%a|%A|%f|%F|%u|%U|%g|%G|%i|%h|%o", "/f"), 0,
		"/f|5|1|512|644|-rw-r--r--|81a4|regular file|0|root|0|root|3|1|4096\n")
	expect(t, run(b, "stat", "-c", "%X %Y %w %W %y", "/f"), 0,
		"1797237000 1797336000 - 0 2026-12-15 12:00:00.000000000 +0000\n")
	expect(t, run(b, "stat", "--format=%05s|%-4s|%.2A|%Q|%%|%", "/f"), 0, "00005|5   |-r|?|%|%\n")
	expect(t, run(b, "stat", "-c", "%F", "/tmp"), 0, "directory\n")
}

func TestStatPrintfEscapesAndNoNewline(t *testing.T) {
	expect(t, run(statBench(), "stat", "--printf", `%s\t%n\n\x41\101`, "/f"), 0, "5\t/f\nAA")
}

func TestStatTerse(t *testing.T) {
	expect(t, run(statBench(), "stat", "-t", "/f"), 0, "/f 5 1 81a4 0 0 0 3 1 0 0 1797237000 1797336000 1797336000 0 4096\n")
}

func TestStatFileSystem(t *testing.T) {
	b := statBench()
	want := "  File: \"/f\"\n    ID: 0        Namelen: 255     Type: xfs\n" +
		"Block size: 4096       Fundamental block size: 4096\n" +
		"Blocks: Total: 524288     Free: 262144     Available: 262144\n" +
		"Inodes: Total: 1000       Free: 900\n"
	expect(t, run(b, "stat", "-f", "/f"), 0, want)
	expect(t, run(b, "stat", "-f", "-t", "/f"), 0, "/f 0 255 0 4096 4096 524288 262144 262144 1000 900\n")
	expect(t, run(b, "stat", "-f", "-c", "%T", "/proc/mounts"), 0, "proc\n")
}

func TestStatErrors(t *testing.T) {
	b := statBench()
	r := run(b, "stat", "/f", "/nope")
	if r.Status != 1 || r.Err != "stat: /nope: No such file or directory\n" || !strings.Contains(r.Out, "/f") {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "stat"); r.Status != 2 || r.Err != "stat: missing operand\n" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "stat", "-Q", "/f"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "stat", "-f", "/nope"); r.Status != 1 {
		t.Fatalf("%+v", r)
	}
}
