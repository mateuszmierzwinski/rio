package regress_test

import (
	"bytes"
	"context"
	"errors"
	"strings"
	"testing"
	"time"

	"go.uber.org/mock/gomock"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress/mocks"
)

const allStarted = "Runlevel: default\n svc  [ started ]\n"

// fakeClock advances by the requested sleep, so waits take no real time.
type fakeClock struct{ now time.Time }

func (c *fakeClock) Now() time.Time { return c.now }
func (c *fakeClock) Sleep(_ context.Context, d time.Duration) error {
	c.now = c.now.Add(d)
	return nil
}

// smallBaseline is one of each kind of check.
func smallBaseline() regress.Baseline {
	return regress.Baseline{
		Services: []string{"svc"},
		HTTP:     []regress.HTTPExpectation{{Name: "page", Port: 80, Path: "/", WantCode: 200, WantBody: "ok"}},
		Commands: []regress.CommandExpectation{{Name: "echo", Command: "echo hi", WantStdout: "hi"}},
	}
}

// fixture is a suite over mocks.
type fixture struct {
	board  *mocks.MockBoard
	prober *mocks.MockProber
	power  *mocks.MockPower
	clock  *fakeClock
	suite  regress.Suite
}

func newFixture(t *testing.T, withPower bool) *fixture {
	ctrl := gomock.NewController(t)
	f := &fixture{board: mocks.NewMockBoard(ctrl), prober: mocks.NewMockProber(ctrl),
		power: mocks.NewMockPower(ctrl), clock: &fakeClock{now: time.Unix(1797000000, 0)}}
	deps := regress.Deps{Board: f.board, Prober: f.prober, Clock: f.clock}
	if withPower {
		deps.Power = f.power
	}
	f.suite = regress.NewSuite(deps, smallBaseline(), "board", "/tmp/n.txt")
	return f
}

// healthyBoard answers every command and terminal session as a working board:
// the NanoG file holds whatever the edit session typed.
func (f *fixture) healthyBoard() {
	var saved string
	f.board.EXPECT().Run(gomock.Any(), gomock.Any()).DoAndReturn(
		func(_ context.Context, cmd string) (regress.CommandResult, error) {
			switch {
			case cmd == "rc-status":
				return regress.CommandResult{Stdout: allStarted}, nil
			case strings.HasPrefix(cmd, "cat "):
				return regress.CommandResult{Stdout: saved + "\n"}, nil
			}
			return regress.CommandResult{Stdout: "hi"}, nil
		}).AnyTimes()
	f.board.EXPECT().RunTerminal(gomock.Any(), "nanog /tmp/n.txt", gomock.Any()).DoAndReturn(
		func(_ context.Context, _ string, steps []regress.TerminalStep) (string, error) {
			if len(steps) > 1 && steps[0].WaitFor == "New file" {
				saved = steps[1].Send
				return "New file", nil
			}
			return "\x1b[1;1H" + saved + "\x1b[24;1H[ Read 1 lines ]", nil
		}).Times(2)
	f.prober.EXPECT().Get(gomock.Any(), "http://board:80/").Return(200, []byte("ok"), nil)
}

func TestHealthyBoardPassesEveryCheck(t *testing.T) {
	f := newFixture(t, false)
	f.healthyBoard()
	r, err := f.suite.Run(context.Background(), regress.RunOptions{Board: "board", ReadyTimeout: time.Minute})
	if err != nil || !r.Pass || r.Failed != 0 || r.Passed != 4 {
		t.Fatalf("report %+v, err %v; want 4 passes", r, err)
	}
}

func TestAFailingCommandFailsTheRunAndSaysWhy(t *testing.T) {
	f := newFixture(t, false)
	f.board.EXPECT().Run(gomock.Any(), "rc-status").Return(regress.CommandResult{Stdout: allStarted}, nil).AnyTimes()
	f.board.EXPECT().Run(gomock.Any(), "echo hi").Return(regress.CommandResult{ExitCode: 127, Stderr: "not found"}, nil)
	f.board.EXPECT().Run(gomock.Any(), gomock.Any()).Return(regress.CommandResult{}, nil).AnyTimes()
	f.board.EXPECT().RunTerminal(gomock.Any(), gomock.Any(), gomock.Any()).Return("", errors.New("no tty"))
	f.prober.EXPECT().Get(gomock.Any(), gomock.Any()).Return(500, nil, nil)
	r, err := f.suite.Run(context.Background(), regress.RunOptions{ReadyTimeout: time.Minute})
	if err != nil || r.Pass || r.Failed != 3 {
		t.Fatalf("report %+v, err %v; want 3 failures (http, echo, nanog)", r, err)
	}
	var out bytes.Buffer
	_ = regress.WriteSummary(&out, r)
	for _, want := range []string{"exit 127, want 0", "status 500, want 200", "no tty", "FAIL"} {
		if !strings.Contains(out.String(), want) {
			t.Errorf("summary lacks %q:\n%s", want, out.String())
		}
	}
}

func TestBootCyclesPowerThenWaitsForServices(t *testing.T) {
	f := newFixture(t, true)
	gomock.InOrder(
		f.power.EXPECT().Cycle(gomock.Any()).Return(nil),
		f.board.EXPECT().Run(gomock.Any(), "rc-status").Return(regress.CommandResult{}, errors.New("refused")).Times(3),
		f.board.EXPECT().Run(gomock.Any(), "rc-status").Return(regress.CommandResult{Stdout: allStarted}, nil),
	)
	f.healthyBoard()
	r, err := f.suite.Run(context.Background(), regress.RunOptions{Boot: true, ReadyTimeout: time.Minute})
	if err != nil || !r.Booted || !r.Pass {
		t.Fatalf("report %+v, err %v; want booted, checked and passing", r, err)
	}
}

func TestBoardThatNeverComesUpIsNotReady(t *testing.T) {
	f := newFixture(t, false)
	f.board.EXPECT().Run(gomock.Any(), "rc-status").Return(regress.CommandResult{}, errors.New("refused")).MinTimes(2)
	_, err := f.suite.Run(context.Background(), regress.RunOptions{ReadyTimeout: 10 * time.Second})
	if !errors.Is(err, regress.ErrNotReady) {
		t.Fatalf("err = %v, want ErrNotReady", err)
	}
}

func TestAServiceThatStaysDownIsAFailedCheckNotAnError(t *testing.T) {
	f := newFixture(t, false)
	down := regress.CommandResult{Stdout: "Runlevel: default\n svc  [ stopped ]\n"}
	f.board.EXPECT().Run(gomock.Any(), "rc-status").Return(down, nil).AnyTimes()
	f.board.EXPECT().Run(gomock.Any(), gomock.Any()).Return(regress.CommandResult{Stdout: "hi"}, nil).AnyTimes()
	f.board.EXPECT().RunTerminal(gomock.Any(), gomock.Any(), gomock.Any()).Return("", nil).AnyTimes()
	f.prober.EXPECT().Get(gomock.Any(), gomock.Any()).Return(200, []byte("ok"), nil)
	r, err := f.suite.Run(context.Background(), regress.RunOptions{ReadyTimeout: 10 * time.Second})
	if err != nil || r.Pass || r.Results[0].Pass || !strings.Contains(r.Results[0].Detail, "svc (stopped)") {
		t.Fatalf("report %+v, err %v; want the services check to name svc", r, err)
	}
}

func TestBootWithoutPowerIsRefused(t *testing.T) {
	f := newFixture(t, false)
	_, err := f.suite.Run(context.Background(), regress.RunOptions{Boot: true, ReadyTimeout: time.Minute})
	if !errors.Is(err, regress.ErrNoPower) {
		t.Fatalf("err = %v, want ErrNoPower", err)
	}
}

func TestNanogCheckFailsWhenTheSavedBytesDiffer(t *testing.T) {
	f := newFixture(t, false)
	f.board.EXPECT().Run(gomock.Any(), gomock.Any()).DoAndReturn(
		func(_ context.Context, cmd string) (regress.CommandResult, error) {
			if cmd == "rc-status" {
				return regress.CommandResult{Stdout: allStarted}, nil
			}
			return regress.CommandResult{Stdout: "hi"}, nil // cat returns the wrong text
		}).AnyTimes()
	f.board.EXPECT().RunTerminal(gomock.Any(), gomock.Any(), gomock.Any()).Return("", nil)
	f.prober.EXPECT().Get(gomock.Any(), gomock.Any()).Return(200, []byte("ok"), nil)
	r, _ := f.suite.Run(context.Background(), regress.RunOptions{ReadyTimeout: time.Minute})
	last := r.Results[len(r.Results)-1]
	if last.Pass || !strings.Contains(last.Detail, "saved file holds hi") {
		t.Fatalf("nanog result %+v, want a byte mismatch", last)
	}
}

func TestReportJSONCarriesTheVerdict(t *testing.T) {
	var out bytes.Buffer
	r := regress.Report{Board: "b", Pass: true, Passed: 1, Results: []regress.Result{{Name: "x", Pass: true}}}
	if err := regress.WriteJSON(&out, r); err != nil || !strings.Contains(out.String(), `"pass": true`) {
		t.Fatalf("JSON %s, err %v", out.String(), err)
	}
}
