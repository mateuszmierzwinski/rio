package codec

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// newSumBench is a bench holding "hello\n" at /a and "x" at /b\c.
func newSumBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "hello\n", 0o644)
	b.FS.WriteFile(`/b\c`, "x", 0o644)
	return b
}

func TestCksumMatchesGNU(t *testing.T) {
	b := newSumBench()
	if r := b.Run(Tools()["cksum"], "", "/a", `/b\c`); r.Out != "3015617425 6 /a\n12738659 1 /b\\c\n" || r.Status != 0 {
		t.Errorf("files: %+v", r)
	}
	if r := b.Run(Tools()["cksum"], "hello\n"); r.Out != "3015617425 6\n" {
		t.Errorf("stdin: %q", r.Out)
	}
	if r := b.Run(Tools()["cksum"], "hello\n", "-"); r.Out != "3015617425 6 -\n" {
		t.Errorf("stdin named: %q", r.Out)
	}
	if r := b.Run(Tools()["cksum"], ""); r.Out != "4294967295 0\n" {
		t.Errorf("empty: %q", r.Out)
	}
	if r := b.Run(Tools()["cksum"], strings.Repeat("x", 70000)); r.Out != "4215398528 70000\n" {
		t.Errorf("long: %q", r.Out)
	}
}

func TestSumMatchesGNU(t *testing.T) {
	b := newSumBench()
	if r := b.Run(Tools()["sum"], "", "/a", `/b\c`); r.Out != "36979     1 /a\n00120     1 /b\\c\n" {
		t.Errorf("bsd: %q", r.Out)
	}
	if r := b.Run(Tools()["sum"], "abc"); r.Out != "16556     1\n" {
		t.Errorf("bsd stdin: %q", r.Out)
	}
	if r := b.Run(Tools()["sum"], strings.Repeat("x", 70000), "-r"); r.Out != "60271    69\n" {
		t.Errorf("bsd long: %q", r.Out)
	}
	if r := b.Run(Tools()["sum"], "", "-s", "/a"); r.Out != "542 1 /a\n" {
		t.Errorf("sysv: %q", r.Out)
	}
	if r := b.Run(Tools()["sum"], strings.Repeat("x", 70000), "--sysv"); r.Out != "11520 137\n" {
		t.Errorf("sysv long: %q", r.Out)
	}
}

func TestSumErrors(t *testing.T) {
	b := newSumBench()
	for _, name := range []string{"sum", "cksum"} {
		r := b.Run(Tools()[name], "", "/nosuch", "/a")
		if r.Status != 1 || r.Err != name+": /nosuch: No such file or directory\n" || !strings.HasSuffix(r.Out, " /a\n") {
			t.Errorf("%s missing: %+v", name, r)
		}
		if r := b.Run(Tools()[name], "", "-q"); r.Status != 2 {
			t.Errorf("%s bad option: %+v", name, r)
		}
	}
}
