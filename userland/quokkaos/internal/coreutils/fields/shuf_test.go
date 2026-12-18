package fields

import (
	"slices"
	"strings"
	"testing"
)

// sortedLines is out's lines, sorted: what a permutation must keep.
func sortedLines(out string) []string {
	lines := strings.Split(strings.TrimSuffix(out, "\n"), "\n")
	slices.Sort(lines)
	return lines
}

func TestShufPermutes(t *testing.T) {
	r := run(t, "shuf", "a\nb\nc\nd\n")
	if r.Status != 0 || !slices.Equal(sortedLines(r.Out), []string{"a", "b", "c", "d"}) {
		t.Errorf("file: %q %d", r.Out, r.Status)
	}
	r = run(t, "shuf", "", "-e", "x", "y", "z")
	if !slices.Equal(sortedLines(r.Out), []string{"x", "y", "z"}) {
		t.Errorf("-e: %q", r.Out)
	}
	r = run(t, "shuf", "", "-i", "5-9")
	if !slices.Equal(sortedLines(r.Out), []string{"5", "6", "7", "8", "9"}) {
		t.Errorf("-i: %q", r.Out)
	}
}

func TestShufCountAndRepeat(t *testing.T) {
	r := run(t, "shuf", "", "-i", "1-1000000000000", "-n", "3")
	lines := sortedLines(r.Out)
	if len(lines) != 3 || lines[0] == lines[1] || lines[1] == lines[2] {
		t.Errorf("-n 3 of a huge range: %q", r.Out)
	}
	r = run(t, "shuf", "", "-r", "-n", "50", "-e", "q")
	if r.Out != strings.Repeat("q\n", 50) {
		t.Errorf("-r: %q", r.Out)
	}
	expect(t, run(t, "shuf", "", "-n", "0", "-e", "a"), "")
	expect(t, run(t, "shuf", "", "-i", "3-2"), "")
	expect(t, run(t, "shuf", "", "-z", "-e", "a"), "a\x00")
}

func TestShufOutputFile(t *testing.T) {
	b := newBench()
	expect(t, b.Run(Tools()["shuf"], "", "-o", "/out", "-e", "k"), "")
	if b.FS.Content("/out") != "k\n" {
		t.Errorf("-o: %q", b.FS.Content("/out"))
	}
}

func TestShufErrors(t *testing.T) {
	hint := "\nTry 'shuf --help' for more information.\n"
	expectFail(t, run(t, "shuf", "", "-e", "-i", "1-2"), 2, "shuf: cannot combine -e and -i options"+hint)
	expectFail(t, run(t, "shuf", "", "-i", "1-2", "x"), 2, "shuf: extra operand 'x'"+hint)
	expectFail(t, run(t, "shuf", "", "a", "b"), 2, "shuf: extra operand 'b'"+hint)
	expectFail(t, run(t, "shuf", "", "-i", "9-1"), 1, "shuf: invalid input range: '9-1'\n")
	expectFail(t, run(t, "shuf", "", "-n", "x", "-e", "a"), 1, "shuf: invalid line count: 'x'\n")
	expectFail(t, run(t, "shuf", "", "-r", "-e"), 1, "shuf: no lines to repeat\n")
	expectFail(t, run(t, "shuf", "", "nofile"), 1, "shuf: nofile: No such file or directory\n")
	if r := run(t, "shuf", "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
