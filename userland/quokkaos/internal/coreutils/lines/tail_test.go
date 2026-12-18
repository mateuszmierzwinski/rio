package lines

import (
	"context"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestTailCounts(t *testing.T) {
	want(t, run(t, "tail", twelve), "3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n", 0)
	want(t, run(t, "tail", twelve, "-n", "2"), "11\n12\n", 0)
	want(t, run(t, "tail", twelve, "-2"), "11\n12\n", 0)
	want(t, run(t, "tail", "1\n2\n3\n", "-n", "+2"), "2\n3\n", 0)
	want(t, run(t, "tail", "1\n2\n3\n", "-n", "+0"), "1\n2\n3\n", 0)
	want(t, run(t, "tail", "1\n2\n3", "-n", "2"), "2\n3", 0)
	want(t, run(t, "tail", "a\nb\n", "-c", "3"), "\nb\n", 0)
	want(t, run(t, "tail", "abcdef", "-c", "+3"), "cdef", 0)
	want(t, run(t, "tail", "abc", "-n", "0"), "", 0)
}

func TestTailHeaders(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f1", "hello\n", 0o644)
	b.FS.WriteFile("/f2", "hello\nworld\n", 0o644)
	want(t, b.Run(tailTool{}, "", "-n", "+1", "/f2", "/f1"), "==> /f2 <==\nhello\nworld\n\n==> /f1 <==\nhello\n", 0)
	want(t, b.Run(tailTool{}, "", "-q", "-n1", "/f2", "/f1"), "world\nhello\n", 0)
	want(t, b.Run(tailTool{}, "x\n", "-v"), "==> standard input <==\nx\n", 0)
}

func TestTailLastBytesOfALargeInput(t *testing.T) {
	in := strings.Repeat("0123456789", 20*bufSize)
	want(t, run(t, "tail", in, "-c", "12"), "890123456789", 0)
	want(t, run(t, "tail", in, "-c", "-5"), "56789", 0)
}

func TestTailRefusesABadCount(t *testing.T) {
	r := run(t, "tail", "", "-n", "1x")
	if r.Status != 1 || r.Err != "tail: invalid number of lines: '1x'\n" {
		t.Errorf("%+v", r)
	}
}

// pollingSys is a fake machine whose Sleep runs a step for each poll and
// ends the run after the last.
type pollingSys struct {
	*coretest.Sys
	steps  []func()
	cancel context.CancelFunc
	slept  int
}

// Sleep runs the next step, or cancels the run when none is left.
func (p *pollingSys) Sleep(ctx context.Context, d time.Duration) bool {
	if p.slept == len(p.steps) {
		p.cancel()
		return false
	}
	p.steps[p.slept]()
	p.slept++
	return p.Sys.Sleep(ctx, d)
}

// follow runs tail with args on b, one poll per step.
func follow(b *coretest.Bench, steps []func(), args ...string) (coretest.Result, *pollingSys) {
	ctx, cancel := context.WithCancel(context.Background())
	sys := &pollingSys{Sys: b.Sys, steps: steps, cancel: cancel}
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdin: strings.NewReader(""), Stdout: &out, Stderr: &errOut, FS: b.FS, Sys: sys}
	st := tailTool{}.Run(ctx, env, args)
	return coretest.Result{Out: out.String(), Err: errOut.String(), Status: st}, sys
}

// appendTo is a step appending text to a file of b.
func appendTo(b *coretest.Bench, file, text string) func() {
	return func() {
		b.FS.WriteFile(file, b.FS.Content(file)+text, 0o644)
	}
}

func TestTailFollowPrintsWhatIsAppended(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/log", "a\nb\n", 0o644)
	r, sys := follow(b, []func(){appendTo(b, "/log", "c\n"), func() {}, appendTo(b, "/log", "d\ne\n")}, "-f", "-n", "1", "/log")
	want(t, r, "b\nc\nd\ne\n", 0)
	if sys.Slept != 3*time.Second {
		t.Errorf("slept %v", sys.Slept)
	}
}

func TestTailFollowSeveralFilesWithHeaders(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "1\n", 0o644)
	b.FS.WriteFile("/b", "2\n", 0o644)
	r, _ := follow(b, []func(){appendTo(b, "/b", "3\n"), appendTo(b, "/b", "4\n"), appendTo(b, "/a", "5\n")}, "-f", "/a", "/b")
	want(t, r, "==> /a <==\n1\n\n==> /b <==\n2\n3\n4\n\n==> /a <==\n5\n", 0)
}

func TestTailFollowNoticesTruncation(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/log", "long old line\n", 0o644)
	r, _ := follow(b, []func(){func() { b.FS.WriteFile("/log", "new\n", 0o644) }}, "-f", "/log")
	want(t, r, "long old line\nnew\n", 0)
	if r.Err != "tail: /log: file truncated\n" {
		t.Errorf("stderr %q", r.Err)
	}
}

func TestTailFollowByNameWaitsForAFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/log", "x\n", 0o644)
	steps := []func(){
		func() { _ = b.FS.Remove("/log") },
		func() {},
		func() { b.FS.WriteFile("/log", "again\n", 0o644) },
	}
	r, _ := follow(b, steps, "-F", "/log", "/missing")
	want(t, r, "==> /log <==\nx\nagain\n", 1)
	wantErr := "tail: /missing: No such file or directory\n" +
		"tail: '/log' has become inaccessible: No such file or directory\n" +
		"tail: '/log' has appeared;  following new file\n"
	if r.Err != wantErr {
		t.Errorf("stderr %q", r.Err)
	}
}

func TestTailFollowWithNothingToFollow(t *testing.T) {
	b := coretest.NewBench()
	r, _ := follow(b, nil, "-f", "/missing")
	if r.Status != 1 || !strings.HasSuffix(r.Err, "tail: no files remaining\n") {
		t.Errorf("%+v", r)
	}
	r, _ = follow(b, nil, "-f")
	want(t, r, "", 0)
}

// flushCounter is a standard output that counts the binary's flushes.
type flushCounter struct {
	strings.Builder
	flushes int
}

// Flush counts one flush.
func (f *flushCounter) Flush() error {
	f.flushes++
	return nil
}

func TestTailFollowFlushesBeforeEveryWait(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/log", "a\n", 0o644)
	ctx, cancel := context.WithCancel(context.Background())
	var out flushCounter
	sys := &pollingSys{Sys: b.Sys, steps: []func(){func() {}, func() {}}, cancel: cancel}
	env := &coreutils.Env{Stdin: strings.NewReader(""), Stdout: &out, Stderr: &out, FS: b.FS, Sys: sys}
	tailTool{}.Run(ctx, env, []string{"-f", "/log"})
	if out.flushes != 3 || out.String() != "a\n" {
		t.Errorf("flushes %d, out %q", out.flushes, out.String())
	}
}
