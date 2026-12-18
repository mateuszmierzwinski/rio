package sysinfo

import (
	"context"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestSleepSumsItsOperands(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(sleepTool{}, "", "1", "0.5s", "2m", "1h", "0.5d"), "", "", 0)
	want := time.Second + 500*time.Millisecond + 2*time.Minute + time.Hour + 12*time.Hour
	if b.Sys.Slept != want {
		t.Errorf("slept %v, want %v", b.Sys.Slept, want)
	}
}

func TestSleepErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(sleepTool{}, ""), "", "sleep: missing operand\nTry 'sleep --help' for more information.\n", 1)
	expect(t, b.Run(sleepTool{}, "", "1x"), "", "sleep: invalid time interval '1x'\nTry 'sleep --help' for more information.\n", 1)
	expect(t, b.Run(sleepTool{}, "", "-5"), "", "*", 2)
	if b.Sys.Slept != 0 {
		t.Error("slept after an error")
	}
}

func TestSleepStopsWhenCancelled(t *testing.T) {
	b := coretest.NewBench()
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	env := &coreutils.Env{Stdin: strings.NewReader(""), Stdout: &strings.Builder{}, Stderr: &strings.Builder{},
		FS: b.FS, Sys: b.Sys}
	if st := (sleepTool{}).Run(ctx, env, []string{"inf"}); st != 1 {
		t.Errorf("status %d", st)
	}
}
