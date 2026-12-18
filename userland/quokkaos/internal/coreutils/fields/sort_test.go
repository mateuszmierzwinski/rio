package fields

import "testing"

func TestSortDefaultAndReverse(t *testing.T) {
	expect(t, run(t, "sort", "b\nc\na\n"), "a\nb\nc\n")
	expect(t, run(t, "sort", "b\nc\na"), "a\nb\nc\n")
	expect(t, run(t, "sort", "b\nc\na\n", "-r"), "c\nb\na\n")
}

func TestSortOrderingKinds(t *testing.T) {
	expect(t, run(t, "sort", "10\n9\n-1\n1K\n2M\n", "-h"), "-1\n9\n10\n1K\n2M\n")
	expect(t, run(t, "sort", "x\nX\nb\nB\n", "-f"), "B\nb\nX\nx\n")
	expect(t, run(t, "sort", "x\nX\nb\nB\n", "-fu"), "b\nx\n")
	expect(t, run(t, "sort", "a1.10\na1.9\na1.2~rc\na1.2\n", "-V"), "a1.2~rc\na1.2\na1.9\na1.10\n")
	expect(t, run(t, "sort", "FEB\njan\nfoo\nDEC\n", "-M"), "foo\njan\nFEB\nDEC\n")
	expect(t, run(t, "sort", "1e3\nabc\n2\nnan\n-inf\n", "-g"), "abc\nnan\n-inf\n2\n1e3\n")
	expect(t, run(t, "sort", "10\n9\n-3\n0.5\n", "-n"), "-3\n0.5\n9\n10\n")
	expect(t, run(t, "sort", "b!\na?\n", "-d"), "a?\nb!\n")
	expect(t, run(t, "sort", "b\x01\na\x02\n", "-i"), "a\x02\nb\x01\n")
}

func TestSortKeys(t *testing.T) {
	expect(t, run(t, "sort", "b 2\na 10\nc 1\na 2\n", "-k2n"), "c 1\na 2\nb 2\na 10\n")
	expect(t, run(t, "sort", "a:3\nb:1\nc:2\n", "-t:", "-k2,2nr"), "a:3\nc:2\nb:1\n")
	expect(t, run(t, "sort", " b\n  a\nc\n", "-k1,1"), "  a\n b\nc\n")
	expect(t, run(t, "sort", " b\n  a\nc\n", "-b", "-k1,1"), "  a\n b\nc\n")
	expect(t, run(t, "sort", "abc\nabd\n", "-k1.3r"), "abd\nabc\n")
	expect(t, run(t, "sort", "x 1 b\ny 1 a\nz 0 c\n", "-k2,2n", "-k3"), "z 0 c\ny 1 a\nx 1 b\n")
}

func TestSortLastResortAndStable(t *testing.T) {
	expect(t, run(t, "sort", "a b\na a\n", "-k1,1"), "a a\na b\n")
	expect(t, run(t, "sort", "a b\na a\n", "-s", "-k1,1"), "a b\na a\n")
	expect(t, run(t, "sort", "a a\na b\n", "-r", "-k1,1"), "a b\na a\n")
}

func TestSortUniqueZeroAndOutput(t *testing.T) {
	expect(t, run(t, "sort", "b\na\nb\n", "-u"), "a\nb\n")
	expect(t, run(t, "sort", "x\x00a\x00", "-z"), "a\x00x\x00")
	b := newBench()
	b.FS.WriteFile("/in", "b\na\n", 0o644)
	expect(t, b.Run(Tools()["sort"], "", "-o", "/in", "/in"), "")
	if b.FS.Content("/in") != "a\nb\n" {
		t.Errorf("sort -o onto its input: %q", b.FS.Content("/in"))
	}
}

func TestSortCheck(t *testing.T) {
	expectFail(t, run(t, "sort", "b\na\nc\n", "-c"), 1, "sort: -:2: disorder: a\n")
	expectFail(t, run(t, "sort", "a\na\n", "-cu"), 1, "sort: -:2: disorder: a\n")
	expectFail(t, run(t, "sort", "b\na\n", "-C"), 1, "")
	expect(t, run(t, "sort", "a\nb\n", "-c"), "")
}

func TestSortErrors(t *testing.T) {
	expectFail(t, run(t, "sort", "", "-k0"), 2, "sort: field number is zero: invalid field specification '0'\n")
	expectFail(t, run(t, "sort", "", "-k1.0"), 2, "sort: character offset is zero: invalid field specification '1.0'\n")
	expectFail(t, run(t, "sort", "", "-k1x"), 2, "sort: stray character in field spec: invalid field specification '1x'\n")
	expectFail(t, run(t, "sort", "", "-n", "-g"), 2, "sort: options '-gn' are incompatible\n")
	expectFail(t, run(t, "sort", "", "-t", "ab"), 2, "sort: multi-character tab 'ab'\n")
	expectFail(t, run(t, "sort", "", "-t", ""), 2, "sort: empty tab\n")
	expectFail(t, run(t, "sort", "", "nofile"), 2, "sort: cannot read: nofile: No such file or directory\n")
	expectFail(t, run(t, "sort", "", "-c", "a", "b"), 2, "sort: extra operand 'b' not allowed with -c\n")
	if r := run(t, "sort", "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
	b := newBench()
	expectFail(t, b.Run(Tools()["sort"], "a\n", "-o", "/no/such/out"), 2,
		"sort: open failed: /no/such/out: No such file or directory\n")
}
