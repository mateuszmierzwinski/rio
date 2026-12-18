package grep

import (
	"context"
	"io"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// endless is an input that never ends: n bytes of a line, then lines of
// filler for ever. read counts what grep took from it.
type endless struct {
	first []byte
	read  int64
}

// Read serves the first line, then filler.
func (e *endless) Read(p []byte) (int, error) {
	var n int
	if len(e.first) > 0 {
		n = copy(p, e.first)
		e.first = e.first[n:]
	} else {
		n = copy(p, strings.Repeat("filler\n", len(p)/7+1)[:len(p)])
	}
	e.read += int64(n)
	return n, nil
}

// runOn runs grep with stdin as standard input and a deadline, so a hang
// fails the test instead of the suite.
func runOn(t *testing.T, stdin io.Reader, args ...string) (int, string, string) {
	t.Helper()
	b := coretest.NewBench()
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdin: stdin, Stdout: &out, Stderr: &errOut, FS: b.FS, Sys: b.Sys}
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	st := Tools()["grep"].Run(ctx, env, args)
	if ctx.Err() != nil {
		t.Fatalf("%v: did not finish", args)
	}
	return st, out.String(), errOut.String()
}

// A pattern that backtracks exponentially elsewhere ((a*)*b, ReDoS) runs in
// linear time: RE2 has no backtracking.
func TestCVEPathologicalPatternIsLinear(t *testing.T) {
	line := strings.Repeat("a", 1<<20) + "\n"
	start := time.Now()
	st, out, _ := runOn(t, strings.NewReader(line), "-E", "(a*)*b")
	if st != 1 || out != "" {
		t.Errorf("status %d out %d bytes", st, len(out))
	}
	if d := time.Since(start); d > 10*time.Second {
		t.Errorf("took %v", d)
	}
	if st, _, _ := runOn(t, strings.NewReader(line), "\\(a*\\)*b"); st != 1 {
		t.Errorf("BRE status %d", st)
	}
}

// A back-reference, which RE2 cannot honour, is refused with status 2 and
// a message rather than silently matching something else.
func TestCVEBackReferenceRefused(t *testing.T) {
	st, out, errOut := runOn(t, strings.NewReader("aa\n"), `\(a\)\1`)
	if st != 2 || out != "" || !strings.Contains(errOut, "back-references are not supported") {
		t.Errorf("status %d out %q err %q", st, out, errOut)
	}
	if st, _, _ := runOn(t, strings.NewReader("aa\n"), "-E", `(a)\1`); st != 2 {
		t.Errorf("ERE status %d", st)
	}
}

// Malformed patterns are refused cleanly, never a panic.
func TestCVEMalformedPatterns(t *testing.T) {
	for _, p := range [][2]string{{"-G", "["}, {"-G", `\`}, {"-G", `\(`}, {"-E", "(a"}, {"-E", "[[:nope:]]"},
		{"-E", "a{99999}"}, {"-E", "\xff["}, {"-E", strings.Repeat("(", 5000)}} {
		st, _, errOut := runOn(t, strings.NewReader("x\n"), p[0], p[1])
		if st != 2 || errOut == "" {
			t.Errorf("%.20q: status %d err %q", p, st, errOut)
		}
	}
}

// A symbolic-link loop under -R ends, with GNU's warning, instead of
// recursing for ever.
func TestCVESymlinkLoopUnderR(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/d/sub/f", "hit\n", 0o644)
	for _, l := range [][2]string{{"/d", "/d/sub/up"}, {"..", "/d/sub/parent"}} {
		if err := b.FS.Symlink(l[0], l[1]); err != nil {
			t.Fatal(err)
		}
	}
	done := make(chan coretest.Result, 1)
	go func() { done <- b.Run(Tools()["grep"], "", "-R", "hit", "/d") }()
	select {
	case r := <-done:
		if r.Out != "/d/sub/f:hit\n" || !strings.Contains(r.Err, "recursive directory loop") || r.Status != 0 {
			t.Errorf("%+v", r)
		}
	case <-time.After(20 * time.Second):
		t.Fatal("grep -R hung on a link loop")
	}
}

// -r does not follow a link below its operand at all, so the loop is
// never entered and nothing is reported.
func TestCVESymlinkLoopUnderSmallR(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/d/f", "hit\n", 0o644)
	if err := b.FS.Symlink("/d", "/d/loop"); err != nil {
		t.Fatal(err)
	}
	if r := b.Run(Tools()["grep"], "", "-r", "hit", "/d"); r.Out != "/d/f:hit\n" || r.Err != "" || r.Status != 0 {
		t.Errorf("%+v", r)
	}
}

// grep streams: -q and -m stop reading at the match, so an endless input
// whose first line is huge is answered without reading on, and memory
// holds the current line, never the input.
func TestCVEHugeLineStreams(t *testing.T) {
	in := &endless{first: []byte(strings.Repeat("z", 8<<20) + "needle\n")}
	if st, _, _ := runOn(t, in, "-q", "needle"); st != 0 {
		t.Fatalf("-q status %d", st)
	}
	if in.read > 9<<20 {
		t.Errorf("-q read %d bytes past the match", in.read)
	}
	in = &endless{first: []byte("needle\n")}
	st, out, _ := runOn(t, in, "-m", "1", "needle")
	if st != 0 || out != "needle\n" || in.read > 1<<20 {
		t.Errorf("-m 1: status %d out %q read %d", st, out, in.read)
	}
}

// An endless input with no match ends when the context does.
func TestCVEEndlessInputHonoursContext(t *testing.T) {
	b := coretest.NewBench()
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdin: &endless{}, Stdout: &out, Stderr: &errOut, FS: b.FS, Sys: b.Sys}
	ctx, cancel := context.WithTimeout(context.Background(), 200*time.Millisecond)
	defer cancel()
	done := make(chan int, 1)
	go func() { done <- Tools()["grep"].Run(ctx, env, []string{"needle"}) }()
	select {
	case st := <-done:
		if st != 2 {
			t.Errorf("status %d", st)
		}
	case <-time.After(20 * time.Second):
		t.Fatal("grep ignored its context")
	}
}

// Control characters in a file name reach the output as they are, never
// interpreted, and a NUL in the data marks the file binary rather than
// being printed raw.
func TestCVEControlCharactersAndNUL(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/d/a\x1b[2Jb", "hit\n", 0o644)
	b.FS.WriteFile("/d/z", "hit\x00\x1b]0;owned\x07\n", 0o644)
	r := b.Run(Tools()["grep"], "", "-r", "hit", "/d")
	if r.Out != "/d/a\x1b[2Jb:hit\nBinary file /d/z matches\n" {
		t.Errorf("%q", r.Out)
	}
}
