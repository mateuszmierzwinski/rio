package lines

import (
	"context"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestCatCopiesFilesAndStandardInput(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "one\n", 0o644)
	b.FS.WriteFile("/b", "two", 0o644)
	want(t, b.Run(catTool{}, "in\n", "/a", "-", "/b"), "one\nin\ntwo", 0)
	want(t, b.Run(catTool{}, "only stdin"), "only stdin", 0)
}

func TestCatNumbering(t *testing.T) {
	want(t, run(t, "cat", "a\n\nb\n", "-n"), "     1\ta\n     2\t\n     3\tb\n", 0)
	want(t, run(t, "cat", "a\n\nb\n", "-b"), "     1\ta\n\n     2\tb\n", 0)
	want(t, run(t, "cat", "a\n\nb\n", "-bn"), "     1\ta\n\n     2\tb\n", 0)
	want(t, run(t, "cat", "a\n\n\n\nb\n", "-sn"), "     1\ta\n     2\t\n     3\tb\n", 0)
}

func TestCatNumbersOnAcrossFilesMidLine(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "a", 0o644)
	want(t, b.Run(catTool{}, "", "-n", "/f", "/f"), "     1\taa", 0)
}

func TestCatShowsCharacters(t *testing.T) {
	want(t, run(t, "cat", "a\tb\n", "-A"), "a^Ib$\n", 0)
	want(t, run(t, "cat", "\x01\x80\xff\x7f\n", "-v"), "^AM-^@M-^?^?\n", 0)
	want(t, run(t, "cat", "a\tb\n", "-e"), "a\tb$\n", 0)
	want(t, run(t, "cat", "a\tb\x01\n", "-t"), "a^Ib^A\n", 0)
	want(t, run(t, "cat", "a\tb\n", "-T", "-E"), "a^Ib$\n", 0)
	want(t, run(t, "cat", "x\n", "--show-ends", "-u"), "x$\n", 0)
}

func TestCatNumbersALongLineOnce(t *testing.T) {
	long := strings.Repeat("x", 3*bufSize) + "\n"
	r := run(t, "cat", long+"y\n", "-n")
	if r.Out != "     1\t"+long+"     2\ty\n" {
		t.Errorf("long line numbered wrongly (%d bytes)", len(r.Out))
	}
}

func TestCatFlushesBeforeEveryRead(t *testing.T) {
	b := coretest.NewBench()
	var out flushCounter
	env := &coreutils.Env{Stdin: strings.NewReader("abc"), Stdout: &out, Stderr: &out, FS: b.FS, Sys: b.Sys}
	if st := (catTool{}).Run(context.Background(), env, nil); st != 0 || out.String() != "abc" || out.flushes < 2 {
		t.Errorf("status %d, %d flushes, %q", st, out.flushes, out.String())
	}
}
