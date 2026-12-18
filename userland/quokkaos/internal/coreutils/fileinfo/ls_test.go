package fileinfo

import (
	"io/fs"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// lsBench is /d holding a (5 bytes), .hidden, a link l to a and a
// directory sub holding x, with /etc/passwd and /etc/group naming root.
func lsBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/passwd", "root:x:0:0:root:/root:/bin/sh\n", 0o644)
	b.FS.WriteFile("/etc/group", "root:x:0:\n", 0o644)
	b.FS.WriteFile("/d/a", "hello", 0o644)
	b.FS.WriteFile("/d/.hidden", "", 0o644)
	b.FS.WriteFile("/d/sub/x", "", 0o755)
	_ = b.FS.Symlink("a", "/d/l")
	return b
}

func TestLsOnePerLineWhenNotATerminal(t *testing.T) {
	expect(t, run(lsBench(), "ls", "/d"), 0, "a\nl\nsub\n")
}

func TestLsAllAndAlmostAll(t *testing.T) {
	b := lsBench()
	expect(t, run(b, "ls", "-a", "/d"), 0, ".\n..\n.hidden\na\nl\nsub\n")
	expect(t, run(b, "ls", "-A", "/d"), 0, ".hidden\na\nl\nsub\n")
	expect(t, run(b, "ls", "-a", "-A", "/d"), 0, ".hidden\na\nl\nsub\n")
}

func TestLsLongFormat(t *testing.T) {
	want := "total 1\n" +
		"-rw-r--r-- 1 root root 5 Dec 15 12:00 a\n" +
		"lrwxrwxrwx 1 root root 1 Dec 15 12:00 l -> a\n" +
		"drwxr-xr-x 1 root root 0 Dec 15 12:00 sub\n"
	expect(t, run(lsBench(), "ls", "-l", "/d"), 0, want)
}

func TestLsLongOldDateShowsYear(t *testing.T) {
	b := lsBench()
	old := time.Date(2025, 1, 1, 9, 0, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/d/a", old, old)
	expect(t, run(b, "ls", "-l", "/d/a"), 0, "-rw-r--r-- 1 root root 5 Jan  1  2025 /d/a\n")
}

func TestLsLongFutureDateShowsYear(t *testing.T) {
	b := lsBench()
	future := time.Date(2026, 12, 20, 9, 0, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/d/a", future, future)
	expect(t, run(b, "ls", "-l", "/d/a"), 0, "-rw-r--r-- 1 root root 5 Dec 20  2026 /d/a\n")
}

func TestLsLongVariants(t *testing.T) {
	b := lsBench()
	_ = b.FS.Chown("/d/a", 1000, 100)
	expect(t, run(b, "ls", "-n", "/d/a"), 0, "-rw-r--r-- 1 1000 100 5 Dec 15 12:00 /d/a\n")
	expect(t, run(b, "ls", "-g", "/d/a"), 0, "-rw-r--r-- 1 100 5 Dec 15 12:00 /d/a\n")
	expect(t, run(b, "ls", "-o", "/d/a"), 0, "-rw-r--r-- 1 1000 5 Dec 15 12:00 /d/a\n")
	expect(t, run(b, "ls", "-l", "-1", "/d"), 0, "a\nl\nsub\n")
}

func TestLsLongAlignsColumns(t *testing.T) {
	b := lsBench()
	b.FS.WriteFile("/e/big", strings.Repeat("x", 12345), 0o600)
	b.FS.WriteFile("/e/s", "1", fs.ModeSetuid|0o755)
	_ = b.FS.Chown("/e/s", 1000, 0)
	want := "total 13\n" +
		"-rw------- 1 root root 12345 Dec 15 12:00 big\n" +
		"-rwsr-xr-x 1 1000 root     1 Dec 15 12:00 s\n"
	expect(t, run(b, "ls", "-l", "/e"), 0, want)
}

func TestLsFullTimeAndTimeStyles(t *testing.T) {
	b := lsBench()
	expect(t, run(b, "ls", "--full-time", "/d/a"), 0,
		"-rw-r--r-- 1 root root 5 2026-12-15 12:00:00.000000000 +0000 /d/a\n")
	expect(t, run(b, "ls", "-l", "--time-style=long-iso", "/d/a"), 0, "-rw-r--r-- 1 root root 5 2026-12-15 12:00 /d/a\n")
	expect(t, run(b, "ls", "-l", "--time-style=iso", "/d/a"), 0, "-rw-r--r-- 1 root root 5 12-15 12:00 /d/a\n")
	expect(t, run(b, "ls", "-l", "--time-style=+%Y/%j", "/d/a"), 0, "-rw-r--r-- 1 root root 5 2026/349 /d/a\n")
}

func TestLsHumanInodeAndBlocks(t *testing.T) {
	b := lsBench()
	b.FS.WriteFile("/e/big", strings.Repeat("x", 2000), 0o644)
	expect(t, run(b, "ls", "-lh", "/e"), 0, "total 2.0K\n-rw-r--r-- 1 root root 2.0K Dec 15 12:00 big\n")
	expect(t, run(b, "ls", "-s", "/e"), 0, "total 2\n2 big\n")
	r := run(b, "ls", "-i", "/d/a")
	if !strings.HasSuffix(r.Out, " /d/a\n") || r.Out[0] < '1' || r.Out[0] > '9' {
		t.Fatalf("%q", r.Out)
	}
}

func TestLsIndicators(t *testing.T) {
	b := lsBench()
	expect(t, run(b, "ls", "-F", "/d"), 0, "a\nl@\nsub/\n")
	expect(t, run(b, "ls", "-p", "/d"), 0, "a\nl\nsub/\n")
	expect(t, run(b, "ls", "-F", "/d/sub"), 0, "x*\n")
	expect(t, run(b, "ls", "-lF", "/d/l"), 0, "lrwxrwxrwx 1 root root 1 Dec 15 12:00 /d/l -> a\n")
}

func TestLsSortKeys(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/s/b.txt", "xx", 0o644)
	b.FS.WriteFile("/s/a.go", "xxxxx", 0o644)
	b.FS.WriteFile("/s/c", "x", 0o644)
	later := time.Date(2026, 12, 15, 13, 0, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/s/c", later, later)
	expect(t, run(b, "ls", "/s"), 0, "a.go\nb.txt\nc\n")
	expect(t, run(b, "ls", "-r", "/s"), 0, "c\nb.txt\na.go\n")
	expect(t, run(b, "ls", "-S", "/s"), 0, "a.go\nb.txt\nc\n")
	expect(t, run(b, "ls", "-t", "/s"), 0, "c\na.go\nb.txt\n")
	expect(t, run(b, "ls", "-X", "/s"), 0, "c\na.go\nb.txt\n")
	expect(t, run(b, "ls", "-St", "/s"), 0, "c\na.go\nb.txt\n")
}

func TestLsVersionSortAndGroupDirectories(t *testing.T) {
	b := coretest.NewBench()
	for _, n := range []string{"f10", "f9", "f1"} {
		b.FS.WriteFile("/v/"+n, "", 0o644)
	}
	b.FS.MkdirAll("/v/zdir")
	expect(t, run(b, "ls", "-v", "/v"), 0, "f1\nf9\nf10\nzdir\n")
	expect(t, run(b, "ls", "--group-directories-first", "/v"), 0, "zdir\nf1\nf10\nf9\n")
}

func TestLsColumnsOnATerminal(t *testing.T) {
	b := coretest.NewBench()
	b.Sys.TTY = "/dev/pts/0"
	b.Environ = append(b.Environ, "COLUMNS=20")
	for _, n := range []string{"one", "two", "three", "four", "five"} {
		b.FS.WriteFile("/c/"+n, "", 0o644)
	}
	expect(t, run(b, "ls", "/c"), 0, "five  one    two\nfour  three\n")
	expect(t, run(b, "ls", "-x", "/c"), 0, "five   four  one\nthree  two\n")
	expect(t, run(b, "ls", "-1", "/c"), 0, "five\nfour\none\nthree\ntwo\n")
	expect(t, run(b, "ls", "-C", "-w", "80", "/c"), 0, "five  four  one  three\ttwo\n")
}

func TestLsCommas(t *testing.T) {
	b := coretest.NewBench()
	for _, n := range []string{"alpha", "bravo", "charlie"} {
		b.FS.WriteFile("/m/"+n, "", 0o644)
	}
	expect(t, run(b, "ls", "-m", "/m"), 0, "alpha, bravo, charlie\n")
	expect(t, run(b, "ls", "-m", "-w", "15", "/m"), 0, "alpha, bravo,\ncharlie\n")
	for _, n := range []string{"one", "two", "three", "four", "five"} {
		b.FS.WriteFile("/g/"+n, "", 0o644)
	}
	expect(t, run(b, "ls", "-m", "-w", "15", "/g"), 0, "five, four,\none, three,\ntwo\n")
}

func TestLsRecursive(t *testing.T) {
	want := "/d:\na\nl\nsub\n\n/d/sub:\nx\n"
	expect(t, run(lsBench(), "ls", "-R", "/d"), 0, want)
}

func TestLsOperandsFilesThenDirectories(t *testing.T) {
	want := "/d/a\n\n/d/sub:\nx\n"
	expect(t, run(lsBench(), "ls", "/d/sub", "/d/a"), 0, want)
	expect(t, run(lsBench(), "ls", "-d", "/d/sub", "/d/a"), 0, "/d/a\n/d/sub\n")
}

func TestLsFollowsOperandLinkToDirectoryUnlessLong(t *testing.T) {
	b := lsBench()
	_ = b.FS.Symlink("sub", "/d/ls")
	expect(t, run(b, "ls", "/d/ls"), 0, "x\n")
	expect(t, run(b, "ls", "-l", "/d/ls"), 0, "lrwxrwxrwx 1 root root 3 Dec 15 12:00 /d/ls -> sub\n")
	expect(t, run(b, "ls", "-lH", "/d/ls"), 0, "total 0\n-rwxr-xr-x 1 root root 0 Dec 15 12:00 x\n")
	expect(t, run(b, "ls", "-lL", "/d/l"), 0, "-rw-r--r-- 1 root root 5 Dec 15 12:00 /d/l\n")
}

func TestLsMissingOperand(t *testing.T) {
	r := run(lsBench(), "ls", "/d/a", "/nope")
	expect(t, r, 2, "/d/a\n")
	if r.Err != "ls: /nope: No such file or directory\n" {
		t.Fatalf("%q", r.Err)
	}
}

func TestLsUsageErrors(t *testing.T) {
	b := lsBench()
	for _, args := range [][]string{{"-K"}, {"--color=purple"}, {"--time-style=weird"}} {
		if r := run(b, "ls", args...); r.Status != 2 || r.Err == "" {
			t.Errorf("%v: %+v", args, r)
		}
	}
	expect(t, run(b, "ls", "--color=always", "/d/a"), 0, "/d/a\n")
	expect(t, run(b, "ls", "--color", "/d/a"), 0, "/d/a\n")
}

func TestLsDefaultsToWorkingDirectory(t *testing.T) {
	b := lsBench()
	b.FS.Cwd = "/d"
	expect(t, run(b, "ls"), 0, "a\nl\nsub\n")
}

func TestLsEmptyDirectoryLongHasTotal(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/empty")
	expect(t, run(b, "ls", "-l", "/empty"), 0, "total 0\n")
	expect(t, run(b, "ls", "/empty"), 0, "")
}
