package fields

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// joinBench is a bench holding join's fixtures.
func joinBench() *coretest.Bench {
	b := newBench()
	b.FS.WriteFile("/j1", "1 a\n2 b\n2 bb\n4 d\n", 0o644)
	b.FS.WriteFile("/j2", "1 x\n2 y\n3 z\n", 0o644)
	b.FS.WriteFile("/k1", "a:1:p\nb:2:q\n", 0o644)
	b.FS.WriteFile("/k2", "x:a\ny:b\n", 0o644)
	b.FS.WriteFile("/ju", "2 a\n1 b\n", 0o644)
	return b
}

func TestJoinPairs(t *testing.T) {
	b, join := joinBench(), Tools()["join"]
	expect(t, b.Run(join, "", "/j1", "/j2"), "1 a x\n2 b y\n2 bb y\n")
	expect(t, b.Run(join, "", "-a1", "/j1", "/j2"), "1 a x\n2 b y\n2 bb y\n4 d\n")
	expect(t, b.Run(join, "", "-v2", "/j1", "/j2"), "3 z\n")
	expect(t, b.Run(join, "", "-v", "1", "-v", "2", "/j1", "/j2"), "3 z\n4 d\n")
	expect(t, b.Run(join, "", "-o", "1.2,2.2,0", "-a2", "-e", "NONE", "/j1", "/j2"),
		"a x 1\nb y 2\nbb y 2\nNONE z 3\n")
	expect(t, b.Run(join, "", "-t:", "-1", "1", "-2", "2", "/k1", "/k2"), "a:1:p:x\nb:2:q:y\n")
	expect(t, b.Run(join, "A 1\n", "-i", "-", "/j2"), "")
	expect(t, b.Run(join, "a 1\n", "-j", "1", "-i", "-", "/k1"), "")
}

func TestJoinIgnoreCase(t *testing.T) {
	b, join := newBench(), Tools()["join"]
	b.FS.WriteFile("/i1", "A 1\n", 0o644)
	b.FS.WriteFile("/i2", "a 2\n", 0o644)
	expect(t, b.Run(join, "", "-i", "/i1", "/i2"), "A 1 2\n")
	expect(t, b.Run(join, "", "/i1", "/i2"), "")
}

func TestJoinOrder(t *testing.T) {
	b, join := joinBench(), Tools()["join"]
	r := b.Run(join, "", "/ju", "/j2")
	expectFail(t, r, 1, "join: /ju:2: is not sorted: 1 b\njoin: input is not in sorted order\n")
	expect(t, b.Run(join, "", "--nocheck-order", "/ju", "/j2"), "2 a y\n")
}

func TestJoinErrors(t *testing.T) {
	b, join := joinBench(), Tools()["join"]
	expectFail(t, b.Run(join, "", "/j1"), 2, "join: missing operand after '/j1'\nTry 'join --help' for more information.\n")
	expectFail(t, b.Run(join, "", "-1", "0", "/j1", "/j2"), 1, "join: invalid field number: '0'\n")
	expectFail(t, b.Run(join, "", "-t", "ab", "/j1", "/j2"), 1, "join: multi-character tab 'ab'\n")
	expectFail(t, b.Run(join, "", "-a", "3", "/j1", "/j2"), 1, "join: invalid file number: '3'\n")
	expectFail(t, b.Run(join, "", "-o", "3.1", "/j1", "/j2"), 1, "join: invalid file number in field spec: '3.1'\n")
	expectFail(t, b.Run(join, "", "-o", "1.x", "/j1", "/j2"), 1, "join: invalid field number: 'x'\n")
	expectFail(t, b.Run(join, "", "/j1", "/nofile"), 1, "join: /nofile: No such file or directory\n")
	if r := b.Run(join, "", "-Q", "/j1", "/j2"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
