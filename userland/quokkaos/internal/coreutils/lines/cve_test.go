package lines

// Hostile input: file names that carry terminal escapes or forge lines,
// endless or enormous input that must stream rather than accumulate,
// malformed patterns and formats that must be refused rather than panic,
// and counts chosen to exhaust memory.

import (
	"context"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// endless is an input with no end: pattern repeated, the run canceled once
// limit bytes have been read.
type endless struct {
	pattern []byte
	read    int
	limit   int
	cancel  context.CancelFunc
}

// Read fills p with the pattern.
func (e *endless) Read(p []byte) (int, error) {
	for i := range p {
		p[i] = e.pattern[(e.read+i)%len(e.pattern)]
	}
	e.read += len(p)
	if e.read >= e.limit {
		e.cancel()
	}
	return len(p), nil
}

// countingWriter counts what was written to it and keeps nothing.
type countingWriter struct{ n int }

// Write counts p.
func (c *countingWriter) Write(p []byte) (int, error) {
	c.n += len(p)
	return len(p), nil
}

// runEndless runs a command on endless input until limit bytes were read,
// returning what it wrote and its status. A command that accumulates
// rather than streams would write nothing before the input ends.
func runEndless(name, pattern string, limit int, args ...string) (int, int) {
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	in := &endless{pattern: []byte(pattern), limit: limit, cancel: cancel}
	out := &countingWriter{}
	b := coretest.NewBench()
	env := &coreutils.Env{Stdin: in, Stdout: out, Stderr: &strings.Builder{}, FS: b.FS, Sys: b.Sys}
	st := Tools()[name].Run(ctx, env, args)
	return out.n, st
}

func TestCVEAnEndlessLineStreamsThrough(t *testing.T) {
	const limit = 8 << 20
	for _, c := range []struct {
		name string
		args []string
	}{
		{"cat", nil}, {"cat", []string{"-A"}}, {"cat", []string{"-n"}}, {"fold", []string{"-w", "80"}},
		{"fold", []string{"-s"}}, {"expand", nil}, {"unexpand", []string{"-a"}}, {"tail", []string{"-c", "+1"}},
		{"head", []string{"-c", "-10"}},
	} {
		n, _ := runEndless(c.name, "word\tword  ", limit, c.args...)
		if n < limit/2 {
			t.Errorf("%s %v wrote %d of %d bytes before the input ended: it is holding the line", c.name, c.args, n, limit)
		}
	}
}

func TestCVEEndlessInputStopsWithTheContext(t *testing.T) {
	for _, name := range []string{"wc", "tac", "rev", "nl", "tee", "head", "tail"} {
		done := make(chan struct{})
		go func() {
			defer close(done)
			_, _ = runEndless(name, "line\n", 1<<20)
		}()
		select {
		case <-done:
		case <-time.After(20 * time.Second):
			t.Fatalf("%s ignored its context", name)
		}
	}
}

func TestCVEHeadStopsReadingEndlessInput(t *testing.T) {
	n, st := runEndless("head", "abc\n", 1<<40, "-n", "3")
	if n != 12 || st != 0 {
		t.Errorf("head wrote %d, status %d", n, st)
	}
}

func TestCVEControlCharactersInFileNames(t *testing.T) {
	b := coretest.NewBench()
	evil := "/tmp/a\x1b]0;pwned\x07\nforged"
	b.FS.WriteFile(evil, "x\n", 0o644)
	for name, flag := range map[string]string{"cat": "-v", "head": "-v", "tail": "-v", "wc": "-l", "nl": "-ba"} {
		r := b.Run(Tools()[name], "", "/nope\x1b[2J", evil, flag)
		if strings.ContainsAny(r.Err, "\x1b\x07") || strings.Count(r.Err, "\n") != 1 {
			t.Errorf("%s: raw control bytes in diagnostics %q", name, r.Err)
		}
		if strings.ContainsAny(r.Out, "\x1b\x07") {
			t.Errorf("%s: raw control bytes in output %q", name, r.Out)
		}
	}
	r := b.Run(headTool{}, "", evil, evil)
	if !strings.Contains(r.Out, `==> '/tmp/a'$'\033'']0;pwned'$'\a'$'\n''forged' <==`) {
		t.Errorf("header %q", r.Out)
	}
}

func TestCVECountsThatWouldExhaustMemory(t *testing.T) {
	want(t, run(t, "head", "a\nb\n", "-n", "-9223372036854775807"), "", 0)
	want(t, run(t, "head", "abc", "-c", "-99999999999999999999"), "", 0)
	want(t, run(t, "tail", "a\nb\n", "-n", "9223372036854775807"), "a\nb\n", 0)
	want(t, run(t, "tail", "abc", "-c", "8EiB"), "", 1)
	want(t, run(t, "tail", "abc", "-c", "99999999999999999999"), "abc", 0)
	if r := run(t, "nl", "a\n", "-w", "2147483647"); r.Status != 1 {
		t.Errorf("nl -w huge: %+v", r)
	}
}

func TestCVEMalformedPatternsAndFormatsAreRefused(t *testing.T) {
	for _, style := range []string{`p\(a\)\1`, "p[abc", `p\`, "p\\{1", "p*"} {
		r := run(t, "nl", "a\n", "-b", style)
		if r.Status == 0 && style != "p*" {
			t.Errorf("nl -b %q accepted: %+v", style, r)
		}
	}
	for _, f := range []string{"%n", "%s", "%*f", "%f%n", "%", "%1$f", "%p", "%.*g", "%99999999999f"} {
		r := run(t, "seq", "", "-f", f, "1")
		if len(r.Out) > 1<<10 {
			t.Errorf("seq -f %q wrote %d bytes", f, len(r.Out))
		}
	}
	if r := run(t, "seq", "", "-f", "%99999999f", "1"); len(r.Out) > 1<<10 {
		t.Errorf("a huge width allocates: %d bytes", len(r.Out))
	}
}

func TestCVETeeWritesOnlyTheNamedPath(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(teeTool{}, "x", "/no/such/../dir/f")
	if r.Status != 1 || b.FS.Exists("/no") || b.FS.Exists("/dir") {
		t.Errorf("tee created directories: %+v", r)
	}
	b.FS.WriteFile("/target", "", 0o644)
	_ = b.FS.Symlink("/target", "/link")
	b.Run(teeTool{}, "through", "/link")
	if b.FS.Content("/target") != "through" {
		t.Error("tee writes through a link, as GNU's does")
	}
}

func TestCVEExpandHugeTabStopDoesNotAllocateIt(t *testing.T) {
	out := &countingWriter{}
	b := coretest.NewBench()
	env := &coreutils.Env{Stdin: strings.NewReader("\tx"), Stdout: out, Stderr: out, FS: b.FS, Sys: b.Sys}
	if st := (expandTool{}).Run(context.Background(), env, []string{"-t", "50000000"}); st != 0 || out.n != 50000001 {
		t.Errorf("status %d, %d bytes", st, out.n)
	}
}
