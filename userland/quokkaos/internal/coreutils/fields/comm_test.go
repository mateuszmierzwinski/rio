package fields

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// commBench is a bench holding /c1 (a b d), /c2 (b c d e) and the
// unsorted /cu (b a).
func commBench() *coretest.Bench {
	b := newBench()
	b.FS.WriteFile("/c1", "a\nb\nd\n", 0o644)
	b.FS.WriteFile("/c2", "b\nc\nd\ne\n", 0o644)
	b.FS.WriteFile("/cu", "b\na\n", 0o644)
	return b
}

func TestCommColumns(t *testing.T) {
	b, comm := commBench(), Tools()["comm"]
	expect(t, b.Run(comm, "", "/c1", "/c2"), "a\n\t\tb\n\tc\n\t\td\n\te\n")
	expect(t, b.Run(comm, "", "-12", "/c1", "/c2"), "b\nd\n")
	expect(t, b.Run(comm, "", "-3", "/c1", "/c2"), "a\n\tc\n\te\n")
	expect(t, b.Run(comm, "", "-1", "/c1", "/c2"), "\tb\nc\n\td\ne\n")
	expect(t, b.Run(comm, "", "--output-delimiter=:", "/c1", "/c2"), "a\n::b\n:c\n::d\n:e\n")
	expect(t, b.Run(comm, "b\nz\n", "/c1", "-"), "a\n\t\tb\nd\n\tz\n")
}

func TestCommOrder(t *testing.T) {
	b, comm := commBench(), Tools()["comm"]
	r := b.Run(comm, "", "/cu", "/c2")
	expectFail(t, r, 1, "comm: file 1 is not in sorted order\ncomm: input is not in sorted order\n")
	if r.Out != "\t\tb\na\n\tc\n\td\n\te\n" {
		t.Errorf("out %q", r.Out)
	}
	expect(t, b.Run(comm, "", "--nocheck-order", "/cu", "/c2"), "\t\tb\na\n\tc\n\td\n\te\n")
}

func TestCommErrors(t *testing.T) {
	b, comm := commBench(), Tools()["comm"]
	expectFail(t, b.Run(comm, "", "/c1"), 2, "comm: missing operand after '/c1'\nTry 'comm --help' for more information.\n")
	expectFail(t, b.Run(comm, "", "/c1", "/c2", "/c3"), 2,
		"comm: extra operand '/c3'\nTry 'comm --help' for more information.\n")
	expectFail(t, b.Run(comm, "", "/c1", "/nofile"), 1, "comm: /nofile: No such file or directory\n")
	if r := b.Run(comm, "", "-Q", "/c1", "/c2"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
