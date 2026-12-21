package main

import (
	"errors"
	"reflect"
	"testing"
)

// fakePower records calls in order; writes to failPath fail with failErr.
type fakePower struct {
	calls    []string
	root     bool
	failPath string
	failErr  error
	report   string
}

func (f *fakePower) Sync() { f.calls = append(f.calls, "sync") }

func (f *fakePower) WriteFile(path, text string) error {
	f.calls = append(f.calls, path+"="+text)
	if path == f.failPath {
		return f.failErr
	}
	return nil
}

func (f *fakePower) ReadFile(path string) (string, error) {
	f.calls = append(f.calls, "read "+path)
	return f.report, nil
}

func (f *fakePower) IsRoot() bool { return f.root }

const sampleReport = "result: 0\nstate: restored\npages: 74101\nstored: 10968\n"

func TestSyncThenModeThenState(t *testing.T) {
	f := &fakePower{root: true, report: sampleReport}
	got, err := newHibernator(f).Do("reboot")
	if err != nil {
		t.Fatalf("Do: %v", err)
	}
	want := []string{"sync", diskPath + "=reboot", statePath + "=disk", "read " + reportPath}
	if !reflect.DeepEqual(f.calls, want) {
		t.Fatalf("calls = %v, want %v", f.calls, want)
	}
	if got != "result: 0, state: restored" {
		t.Fatalf("report = %q", got)
	}
}

func TestNoModeKeepsTheKernels(t *testing.T) {
	f := &fakePower{root: true}
	if _, err := newHibernator(f).Do(""); err != nil {
		t.Fatalf("Do: %v", err)
	}
	for _, c := range f.calls {
		if c == diskPath+"=" {
			t.Fatalf("wrote an empty mode: %v", f.calls)
		}
	}
	if len(f.calls) != 3 {
		t.Fatalf("calls = %v, want sync, state, read", f.calls)
	}
}

func TestOnlyRoot(t *testing.T) {
	f := &fakePower{}
	if _, err := newHibernator(f).Do("test"); !errors.Is(err, errNotRoot) {
		t.Fatalf("err = %v, want errNotRoot", err)
	}
	if len(f.calls) != 0 {
		t.Fatalf("calls = %v, want none", f.calls)
	}
}

func TestUnknownModeTouchesNothing(t *testing.T) {
	f := &fakePower{root: true}
	if _, err := newHibernator(f).Do("suspend"); !errors.Is(err, errUnknownMode) {
		t.Fatalf("err = %v, want errUnknownMode", err)
	}
	if len(f.calls) != 0 {
		t.Fatalf("calls = %v, want none", f.calls)
	}
}

// A refusal by the kernel (EBUSY: USB in use) is returned with the report.
func TestARefusalIsReportedWithTheReason(t *testing.T) {
	busy := errors.New("device or resource busy")
	f := &fakePower{root: true, failPath: statePath, failErr: busy, report: "result: -16\nstate: USB (xHCI) is in use\n"}
	got, err := newHibernator(f).Do("")
	if !errors.Is(err, busy) || got != "result: -16, state: USB (xHCI) is in use" {
		t.Fatalf("got %q, %v", got, err)
	}
}

func TestAModeTheKernelRefusesStopsBeforeTheState(t *testing.T) {
	f := &fakePower{root: true, failPath: diskPath, failErr: errors.New("invalid")}
	if _, err := newHibernator(f).Do("test"); err == nil {
		t.Fatal("want an error")
	}
	for _, c := range f.calls {
		if c == statePath+"=disk" {
			t.Fatalf("hibernated after the mode failed: %v", f.calls)
		}
	}
}

func TestOutcome(t *testing.T) {
	cases := map[string]string{
		sampleReport:            "result: 0, state: restored",
		"":                      "",
		"pages: 3\nnoise\n":     "",
		"state: written\n":      "state: written",
		"xstate: no\nresult: 1": "result: 1",
	}
	for in, want := range cases {
		if got := outcome(in); got != want {
			t.Errorf("outcome(%q) = %q, want %q", in, got, want)
		}
	}
}

func BenchmarkOutcome(b *testing.B) {
	for b.Loop() {
		outcome(sampleReport)
	}
}
