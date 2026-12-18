package lines

import (
	"context"
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// limitedWriter takes up to room bytes, then fails like a closed pipe.
type limitedWriter struct {
	strings.Builder
	room int
}

// errPipe is the failure limitedWriter returns once full.
var errPipe = errors.New("broken pipe")

// Write keeps what fits and fails when there is no room left.
func (w *limitedWriter) Write(p []byte) (int, error) {
	if w.room <= 0 {
		return 0, errPipe
	}
	n := min(len(p), w.room)
	w.room -= n
	_, _ = w.Builder.Write(p[:n])
	return n, nil
}

// runYes runs yes into a writer with room bytes, under ctx.
func runYes(ctx context.Context, room int, args ...string) (string, string, int) {
	out := &limitedWriter{room: room}
	var errOut strings.Builder
	st := yesTool{}.Run(ctx, &coreutils.Env{Stdout: out, Stderr: &errOut}, args)
	return out.String(), errOut.String(), st
}

func TestYesStopsAtAWriteError(t *testing.T) {
	out, errOut, st := runYes(context.Background(), 9)
	if out != "y\ny\ny\ny\ny" || st != 1 || errOut != "yes: standard output: broken pipe\n" {
		t.Errorf("%q %q %d", out, errOut, st)
	}
	out, _, _ = runYes(context.Background(), 14, "--", "a", "b")
	if out != "a b\na b\na b\na " {
		t.Errorf("%q", out)
	}
}

func TestYesStopsWhenTheContextEnds(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if out, _, st := runYes(ctx, 100); out != "" || st != 0 {
		t.Errorf("%q %d", out, st)
	}
}

func TestYesLinesFillABlock(t *testing.T) {
	if b := yesLines(nil); len(b) != yesBlock || string(b[:4]) != "y\ny\n" {
		t.Errorf("block of %d", len(b))
	}
	long := strings.Repeat("x", 2*yesBlock)
	if b := yesLines([]string{long}); string(b) != long+"\n" {
		t.Error("a line longer than a block is written whole")
	}
}
