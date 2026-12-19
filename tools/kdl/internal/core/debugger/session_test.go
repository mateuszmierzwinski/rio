package debugger

import (
	"context"
	"errors"
	"strings"
	"testing"
)

// entered returns a Session at b's prompt.
func entered(t *testing.T, b *fakeBoard) Session {
	t.Helper()
	s := New(b, testConfig)
	if _, err := s.Enter(context.Background()); err != nil {
		t.Fatalf("Enter: %v", err)
	}
	return s
}

func TestEnterBreaksIn(t *testing.T) {
	b := &fakeBoard{replay: "old boot text\nkdl> KDL> threads\n*** KDL: old\nkdl> "}
	e, err := New(b, testConfig).Enter(context.Background())
	if err != nil || e.AlreadyThere || e.Reason != "break-in" || len(e.Records) != 2 {
		t.Fatalf("Enter = %+v, %v", e, err)
	}
	if v, _ := e.Records[1].Get("harts_parked"); v != "e" {
		t.Errorf("harts_parked = %q", v)
	}
}

func TestEnterAfterAPanicTypesNoSequence(t *testing.T) {
	b := &fakeBoard{stopped: true, panicked: true}
	e, err := New(b, testConfig).Enter(context.Background())
	if err != nil || !e.AlreadyThere || len(b.commands) != 0 {
		t.Fatalf("Enter = %+v, %v; typed %q", e, err, b.commands)
	}
}

func TestEnterNobodyThere(t *testing.T) {
	if _, err := New(&fakeBoard{deaf: true}, testConfig).Enter(context.Background()); !errors.Is(err, ErrNoDebugger) {
		t.Fatalf("err = %v, want ErrNoDebugger", err)
	}
}

func TestEnterCancelled(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if _, err := New(&fakeBoard{}, testConfig).Enter(ctx); !errors.Is(err, context.Canceled) {
		t.Fatalf("err = %v, want Canceled", err)
	}
}

func TestRunParsesByteByByte(t *testing.T) {
	b := &fakeBoard{chunk: 1, answers: map[string]string{
		"thread 7": "thread tid=7 name=\"a b\" state=blocked\nuser pc=0x10\n",
		"quiet":    "",
	}}
	s := entered(t, b)
	a, err := s.Run(context.Background(), "thread 7")
	if err != nil || a.RC != 0 || len(a.Records) != 2 || a.Records[0].Name != "thread" {
		t.Fatalf("Run = %+v, %v", a, err)
	}
	if a, err = s.Run(context.Background(), "quiet"); err != nil || len(a.Records) != 0 {
		t.Errorf("an empty answer = %+v, %v", a, err)
	}
}

func TestRunRefusedCommandIsAnAnswer(t *testing.T) {
	a, err := entered(t, &fakeBoard{}).Run(context.Background(), "nonsense")
	if err != nil || a.RC != 127 || len(a.Records) != 1 {
		t.Fatalf("Run = %+v, %v", a, err)
	}
}

func TestRunDamagedAnswers(t *testing.T) {
	for output, want := range map[string]error{
		"RAW:KDL> x\nthread tid=1 na\nKDL_END rc=0\n": ErrNotRecord,
		"RAW:KDL> x\na=1\nKDL_END rc=zero\n":          ErrTrailer,
		"RAW:KDL> x\na=1\n":                           context.DeadlineExceeded,
		"RAW:KD> x\nKDL_END rc=0\n":                   context.DeadlineExceeded,
		"RAW:KDL> x\n" + strings.Repeat("log text="+strings.Repeat("y", 1000)+"\n", 5000): ErrTooLong,
	} {
		s := entered(t, &fakeBoard{answers: map[string]string{"x": output}})
		if _, err := s.Run(context.Background(), "x"); !errors.Is(err, want) {
			t.Errorf("%.40q: err = %v, want %v", output, err, want)
		}
	}
}

func TestRunGoesOnAfterADamagedAnswer(t *testing.T) {
	s := entered(t, &fakeBoard{answers: map[string]string{"x": "RAW:KDL> x\nbroken\nKDL_END rc=0\n", "y": "a=1\n"}})
	_, _ = s.Run(context.Background(), "x")
	if a, err := s.Run(context.Background(), "y"); err != nil || len(a.Records) != 1 {
		t.Fatalf("Run = %+v, %v", a, err)
	}
}

func TestRunRefusesWhatThePromptCannotTake(t *testing.T) {
	b := &fakeBoard{}
	s := entered(t, b)
	if _, err := s.Run(context.Background(), "bt\rreboot"); !errors.Is(err, ErrBadCommand) || len(b.commands) != 0 {
		t.Fatalf("err = %v, sent %q", err, b.commands)
	}
}

func TestContinue(t *testing.T) {
	b := &fakeBoard{}
	if err := entered(t, b).Continue(context.Background()); err != nil || b.stopped {
		t.Errorf("Continue: %v, stopped %v", err, b.stopped)
	}
	if err := entered(t, &fakeBoard{stopped: true, panicked: true}).Continue(context.Background()); !errors.Is(err, ErrStaysStopped) {
		t.Errorf("after a panic: %v, want ErrStaysStopped", err)
	}
}
