package sed

import (
	"context"
	"strings"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// errCase is a run that GNU sed refuses: its status and its message.
type errCase struct {
	args   []string
	status int
	err    string
}

// runErrCases checks each case's status and standard error exactly.
func runErrCases(t *testing.T, cases []errCase) {
	t.Helper()
	for _, c := range cases {
		r := coretest.NewBench().Run(sedTool{}, "a\n", c.args...)
		if r.Status != c.status || r.Err != c.err {
			t.Errorf("sed %q: status %d err %q, want %d %q", c.args, r.Status, r.Err, c.status, c.err)
		}
	}
}

func TestScriptErrors(t *testing.T) {
	e := func(s string) string { return "sed: -e expression #1, char " + s + "\n" }
	runErrCases(t, []errCase{
		{[]string{"s/a/b"}, 1, e("5: unterminated `s' command")},
		{[]string{"s/a"}, 1, e("3: unterminated `s' command")},
		{[]string{"k"}, 1, e("1: unknown command: `k'")},
		{[]string{"{p"}, 1, e("0: unmatched `{'")},
		{[]string{"}"}, 1, e("1: unexpected `}'")},
		{[]string{"p x"}, 1, e("3: extra characters after command")},
		{[]string{"s/a/b/q"}, 1, e("7: unknown option to `s'")},
		{[]string{"s/a/b/gg"}, 1, e("8: multiple `g' options to `s' command")},
		{[]string{"s/a/b/pp"}, 1, e("8: multiple `p' options to `s' command")},
		{[]string{"s/a/b/0"}, 1, e("7: number option to `s' command may not be zero")},
		{[]string{"s/a/b/2g3"}, 1, e("9: multiple number options to `s' command")},
		{[]string{`s/\(a\)/\2/`}, 1, e("11: invalid reference \\2 on `s' command's RHS")},
		{[]string{`s/\(a\)\1/x/`}, 1, e("12: back-references are not supported")},
		{[]string{"y/ab/c/"}, 1, e("7: strings for `y' command are different lengths")},
		{[]string{"y/ab/cd"}, 1, e("7: unterminated `y' command")},
		{[]string{"a"}, 1, e("1: expected \\ after `a', `c' or `i'")},
		{[]string{"1,2q"}, 1, e("4: command only uses one address")},
		{[]string{"1:a"}, 1, e("2: : doesn't want any addresses")},
		{[]string{":"}, 1, e("1: \":\" lacks a label")},
		{[]string{"0p"}, 1, e("2: invalid usage of line address 0")},
		{[]string{"0,5p"}, 1, e("4: invalid usage of line address 0")},
		{[]string{"1,p"}, 1, e("2: unexpected `,'")},
		{[]string{"/abc"}, 1, e("4: unterminated address regex")},
		{[]string{"1!!p"}, 1, e("3: multiple `!'s")},
		{[]string{"1"}, 1, e("1: missing command")},
		{[]string{"r"}, 1, e("1: missing filename in r/R/w/W commands")},
		{[]string{"e ls"}, 1, e("1: e command not supported")},
		{[]string{"s/a/b/e"}, 1, e("7: e option to `s' command not supported")},
		{[]string{"--sandbox", "w /tmp/x"}, 1, e("1: e/r/w commands disabled in sandbox mode")},
		{[]string{"1#x"}, 1, e("2: comments don't accept any addresses")},
		{[]string{"b foo"}, 1, "sed: can't find label for jump to `foo'\n"},
		{[]string{"-e", "p", "-e", "k"}, 1, "sed: -e expression #2, char 1: unknown command: `k'\n"},
	})
}

func TestScriptFileError(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/s.sed", "p\n\nk\n", 0o644)
	r := b.Run(sedTool{}, "a\n", "-f", "/s.sed")
	if r.Status != 1 || r.Err != "sed: file /s.sed line 3: unknown command: `k'\n" {
		t.Errorf("%d %q", r.Status, r.Err)
	}
}

func TestUsageErrors(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(sedTool{}, ""); r.Status != 1 || r.Err != "sed: no script specified\n" {
		t.Errorf("no script: %d %q", r.Status, r.Err)
	}
	if r := b.Run(sedTool{}, "", "--bogus", "p"); r.Status != 1 || !strings.Contains(r.Err, "bogus") {
		t.Errorf("bad option: %d %q", r.Status, r.Err)
	}
	if r := b.Run(sedTool{}, "", "-f", "/nosuch"); r.Status != 1 ||
		r.Err != "sed: couldn't open file /nosuch: No such file or directory\n" {
		t.Errorf("-f missing: %d %q", r.Status, r.Err)
	}
	if r := b.Run(sedTool{}, "", "--debug", "p"); r.Status != 1 {
		t.Errorf("--debug: %d", r.Status)
	}
}

func TestInputErrors(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x\n", 0o644)
	b.FS.MkdirAll("/d")
	b.FS.WriteFile("/e", "y\n", 0o644)
	r := b.Run(sedTool{}, "", "p", "/nosuch", "/a", "/d", "/e")
	want := "sed: can't read /nosuch: No such file or directory\nsed: read error on /d: Is a directory\n"
	if r.Status != 4 || r.Out != "x\nx\n" || r.Err != want {
		t.Errorf("%d %q %q", r.Status, r.Out, r.Err)
	}
}

func TestRuntimeErrors(t *testing.T) {
	r := coretest.NewBench().Run(sedTool{}, "a\n", "s//x/")
	if r.Status != 1 || r.Err != "sed: no previous regular expression\n" {
		t.Errorf("%d %q", r.Status, r.Err)
	}
}

func TestExitCodes(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(sedTool{}, "a\nb\n", "q5"); r.Status != 5 || r.Out != "a\n" {
		t.Errorf("q5: %d %q", r.Status, r.Out)
	}
	if r := b.Run(sedTool{}, "a\nb\n", "2Q 7"); r.Status != 7 || r.Out != "a\n" {
		t.Errorf("Q 7: %d %q", r.Status, r.Out)
	}
}

// fullWriter is standard output on a full disk: every write fails.
type fullWriter struct{ writes int }

// Write counts the attempt and fails it with ENOSPC.
func (w *fullWriter) Write([]byte) (int, error) {
	w.writes++
	return 0, syscall.ENOSPC
}

// A failed flush under -u is a write error: GNU sed stops there with
// status 4 and reports it once.
func TestUnbufferedFlushFailureStops(t *testing.T) {
	var errOut strings.Builder
	out := &fullWriter{}
	b := coretest.NewBench()
	env := &coreutils.Env{Stdin: strings.NewReader("a\nb\nc\n"), Stdout: out, Stderr: &errOut, FS: b.FS, Sys: b.Sys}
	st := sedTool{}.Run(context.Background(), env, []string{"-u", "p"})
	if st != 4 || out.writes != 1 || strings.Count(errOut.String(), "sed: ") != 1 {
		t.Errorf("%d %d %q", st, out.writes, errOut.String())
	}
}

// A read error ends sed even with -s: the files after it are not read.
func TestSeparateStreamsStopAtAReadError(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x\n", 0o644)
	b.FS.MkdirAll("/d")
	r := b.Run(sedTool{}, "", "-s", "p", "/d", "/a")
	if r.Status != 4 || r.Out != "" || r.Err != "sed: read error on /d: Is a directory\n" {
		t.Errorf("%d %q %q", r.Status, r.Out, r.Err)
	}
}
