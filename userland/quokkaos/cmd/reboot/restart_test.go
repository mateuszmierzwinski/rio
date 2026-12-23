package main

import (
	"errors"
	"syscall"
	"testing"
)

// fakeKernel records the calls in order and answers Reboot with err.
type fakeKernel struct {
	calls []string
	cmd   int
	err   error
}

func (f *fakeKernel) Sync() { f.calls = append(f.calls, "sync") }

// Farewell makes the fake the desktop too: one list keeps the order.
func (f *fakeKernel) Farewell(action string) { f.calls = append(f.calls, "farewell "+action) }

func (f *fakeKernel) Reboot(cmd int) error {
	f.calls = append(f.calls, "reboot")
	f.cmd = cmd
	return f.err
}

func TestRestartSyncsFirst(t *testing.T) {
	f := &fakeKernel{}
	if err := newRestarter(f, f).Do("restart"); err != nil {
		t.Fatalf("Do: %v", err)
	}
	if len(f.calls) != 3 || f.calls[0] != "farewell restart" || f.calls[1] != "sync" || f.calls[2] != "reboot" {
		t.Fatalf("calls = %v, want [farewell sync reboot]", f.calls)
	}
	if f.cmd != syscall.LINUX_REBOOT_CMD_RESTART {
		t.Fatalf("cmd = %#x, want restart", f.cmd)
	}
}

func TestPoweroffUsesItsCommand(t *testing.T) {
	f := &fakeKernel{}
	if err := newRestarter(f, f).Do("poweroff"); err != nil {
		t.Fatalf("Do: %v", err)
	}
	if f.cmd != syscall.LINUX_REBOOT_CMD_POWER_OFF {
		t.Fatalf("cmd = %#x, want power off", f.cmd)
	}
}

func TestUnknownActionCallsNothing(t *testing.T) {
	f := &fakeKernel{}
	if err := newRestarter(f, f).Do("halt"); !errors.Is(err, errUnknownAction) {
		t.Fatalf("err = %v, want errUnknownAction", err)
	}
	if len(f.calls) != 0 {
		t.Fatalf("calls = %v, want none", f.calls)
	}
}

func TestRefusalIsReturned(t *testing.T) {
	want := errors.New("refused")
	f := &fakeKernel{err: want}
	if err := newRestarter(f, f).Do("restart"); !errors.Is(err, want) {
		t.Fatalf("err = %v, want %v", err, want)
	}
}
