package lines

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

const twelve = "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n"

func TestHeadCounts(t *testing.T) {
	want(t, run(t, "head", twelve), "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n", 0)
	want(t, run(t, "head", twelve, "-n", "2"), "1\n2\n", 0)
	want(t, run(t, "head", twelve, "-n2"), "1\n2\n", 0)
	want(t, run(t, "head", twelve, "-3"), "1\n2\n3\n", 0)
	want(t, run(t, "head", "1\n2\n3\n", "-n", "-1"), "1\n2\n", 0)
	want(t, run(t, "head", "1\n2\n3\n", "--lines=-5"), "", 0)
	want(t, run(t, "head", "abcdef", "-c", "4"), "abcd", 0)
	want(t, run(t, "head", "abcdef", "-c", "-4"), "ab", 0)
	want(t, run(t, "head", "abc", "-c", "1K"), "abc", 0)
	want(t, run(t, "head", "a\nb", "-n", "0"), "", 0)
}

func TestHeadHeaders(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f1", "hello\n", 0o644)
	b.FS.WriteFile("/f2", "hello\nworld\n", 0o644)
	want(t, b.Run(headTool{}, "", "/f1", "/f2"), "==> /f1 <==\nhello\n\n==> /f2 <==\nhello\nworld\n", 0)
	want(t, b.Run(headTool{}, "", "-q", "/f1", "/f2"), "hello\nhello\nworld\n", 0)
	want(t, b.Run(headTool{}, "x\n", "-v"), "==> standard input <==\nx\n", 0)
}

func TestHeadRefusesABadCount(t *testing.T) {
	r := run(t, "head", "", "-n", "x")
	if r.Status != 1 || r.Err != "head: invalid number of lines: 'x'\n" {
		t.Errorf("%+v", r)
	}
	r = run(t, "head", "", "-c", "1Q")
	if r.Status != 1 || r.Err != "head: invalid number of bytes: '1Q'\n" {
		t.Errorf("%+v", r)
	}
}

func TestHeadStopsReadingAtItsCount(t *testing.T) {
	huge := strings.Repeat("x", 10*bufSize)
	want(t, run(t, "head", huge, "-c", "3"), "xxx", 0)
	want(t, run(t, "head", huge+"\nrest\n", "-n", "1"), huge+"\n", 0)
}
