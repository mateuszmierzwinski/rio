package lines

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestNlDefaults(t *testing.T) {
	want(t, run(t, "nl", "a\n\nb\n"), "     1\ta\n       \n     2\tb\n", 0)
	want(t, run(t, "nl", "a"), "     1\ta\n", 0)
}

func TestNlOptions(t *testing.T) {
	want(t, run(t, "nl", "a\n\nb\n", "-ba", "-nln", "-w3"), "1  \ta\n2  \t\n3  \tb\n", 0)
	want(t, run(t, "nl", "a\nb\n", "-n", "rz", "-w", "3", "-s", ": "), "001: a\n002: b\n", 0)
	want(t, run(t, "nl", "a\nb\nc\n", "-v", "10", "-i", "5", "-w1"), "10\ta\n15\tb\n20\tc\n", 0)
	want(t, run(t, "nl", "a\nb\n", "-bn", "-w2", "-s|"), "   a\n   b\n", 0)
	want(t, run(t, "nl", "apple\nbanana\navocado\n", "-b", "p^a", "-w1"), "1\tapple\n  banana\n2\tavocado\n", 0)
	want(t, run(t, "nl", "x\n", "--number-format=rz", "--number-width=2"), "01\tx\n", 0)
}

func TestNlNumbersOnAcrossFiles(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x\n", 0o644)
	want(t, b.Run(nlTool{}, "y\n", "-w1", "/a", "-"), "1\tx\n2\ty\n", 0)
}

func TestNlRefusals(t *testing.T) {
	for args, msg := range map[string]string{
		"-b x":        "nl: invalid body numbering style: 'x'\n",
		"-n zz":       "nl: invalid line numbering format: 'zz'\n",
		"-w 0":        "nl: invalid line number field width: '0'\n",
		"-w 99999999": "nl: invalid line number field width: '99999999'\n",
		"-b p\\(":     "nl: '\\(': " + "unterminated group",
	} {
		r := run(t, "nl", "a\n", strings.Fields(args)...)
		if r.Status != 1 || !strings.HasPrefix(r.Err, strings.SplitN(msg, "unterminated", 2)[0]) {
			t.Errorf("%s: %+v", args, r)
		}
	}
}
