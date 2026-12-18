package fields

import (
	"fmt"
	"strings"
	"testing"
)

func TestSplitLines(t *testing.T) {
	b := newBench()
	b.FS.WriteFile("/in", "1\n2\n3\n4\n5\n", 0o644)
	b.FS.Cwd = "/tmp"
	expect(t, b.Run(Tools()["split"], "", "-l", "2", "/in"), "")
	for name, want := range map[string]string{"/tmp/xaa": "1\n2\n", "/tmp/xab": "3\n4\n", "/tmp/xac": "5\n"} {
		if got := b.FS.Content(name); got != want {
			t.Errorf("%s: %q", name, got)
		}
	}
	if b.FS.Exists("/tmp/xad") {
		t.Error("an empty piece was made")
	}
}

func TestSplitBytesNumericSuffix(t *testing.T) {
	b := newBench()
	b.FS.WriteFile("/in", "1\n2\n3\n4\n5\n", 0o644)
	expect(t, b.Run(Tools()["split"], "", "-b", "3", "-d", "-a", "3", "--additional-suffix=.txt", "/in", "/pre"), "")
	for name, want := range map[string]string{"/pre000.txt": "1\n2", "/pre001.txt": "\n3\n", "/pre002.txt": "4\n5",
		"/pre003.txt": "\n"} {
		if got := b.FS.Content(name); got != want {
			t.Errorf("%s: %q", name, got)
		}
	}
	expect(t, b.Run(Tools()["split"], strings.Repeat("z", 2500), "-b", "1K", "-", "/k"), "")
	if len(b.FS.Content("/kaa")) != 1024 || len(b.FS.Content("/kac")) != 452 {
		t.Error("-b 1K")
	}
}

func TestSplitSuffixWidens(t *testing.T) {
	b := newBench()
	var in strings.Builder
	for i := 1; i <= 700; i++ {
		fmt.Fprintf(&in, "%d\n", i)
	}
	expect(t, b.Run(Tools()["split"], in.String(), "-l", "1", "-", "/x"), "")
	for name, want := range map[string]string{"/xyz": "650\n", "/xzaaa": "651\n", "/xzabx": "700\n"} {
		if got := b.FS.Content(name); got != want {
			t.Errorf("%s: %q", name, got)
		}
	}
}

func TestSplitSuffixesExhausted(t *testing.T) {
	b := newBench()
	r := b.Run(Tools()["split"], "1\n2\n3\n", "-l", "1", "-a", "1", "-d", "-", "/n")
	expect(t, r, "")
	r = b.Run(Tools()["split"], strings.Repeat("x\n", 11), "-l", "1", "-a", "1", "-d", "-", "/m")
	expectFail(t, r, 1, "split: output file suffixes exhausted\n")
	if b.FS.Content("/m9") != "x\n" {
		t.Error("the last piece before exhaustion")
	}
}

func TestSplitErrors(t *testing.T) {
	hint := "\nTry 'split --help' for more information.\n"
	b := newBench()
	b.FS.WriteFile("/in", "1\n", 0o644)
	split := Tools()["split"]
	expectFail(t, b.Run(split, "", "-l", "0", "/in"), 1, "split: invalid number of lines: '0'\n")
	expectFail(t, b.Run(split, "", "-b", "0", "/in"), 1, "split: invalid number of bytes: '0'\n")
	expectFail(t, b.Run(split, "", "-b", "2x", "/in"), 1, "split: invalid number of bytes: '2x'\n")
	expectFail(t, b.Run(split, "", "-l", "1", "-b", "1", "/in"), 2, "split: cannot split in more than one way"+hint)
	expectFail(t, b.Run(split, "", "--additional-suffix=a/b", "/in"), 2,
		"split: invalid suffix 'a/b', contains directory separator"+hint)
	expectFail(t, b.Run(split, "", "/in", "p", "q"), 2, "split: extra operand 'q'"+hint)
	expectFail(t, b.Run(split, "", "/nofile"), 1, "split: /nofile: No such file or directory\n")
	if r := b.Run(split, "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
