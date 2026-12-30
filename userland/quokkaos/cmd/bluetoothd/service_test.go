package main

import (
	"context"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// keptStatus keeps every status written.
type keptStatus struct{ texts []string }

func (k *keptStatus) Write(text string) error {
	k.texts = append(k.texts, text)
	return nil
}

func (k *keptStatus) last() string {
	if len(k.texts) == 0 {
		return ""
	}
	return k.texts[len(k.texts)-1]
}

// aNamedReport is an advertising report from 01:02:03:04:05:06 (a random address) named "Mouse".
var aNamedReport = []byte{hci.KindEvent, hci.EventLEMeta, 19, hci.SubeventAdvertisingReport, 1, 0, 1, 6, 5, 4, 3, 2, 1,
	7, 6, 0x09, 'M', 'o', 'u', 's', 'e', 0xc8}

// aRoom is a controller with one advertiser in range, and behind it the fake device of link_test.
func aRoom(p *fakePeer) *fakeController {
	fake := &fakeController{data: p.data}
	fake.answer = func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLESetScanEnable && parameters[0] == 1 {
			return [][]byte{complete(op, 0), aNamedReport}
		}
		return p.commands(op, parameters)
	}
	return fake
}

// served is a service over `fake` with a short wait and a clock that stands still.
func served(fake *fakeController, out StatusWriter) *service {
	c := newController(fake, fakeFirmware{}, &quietLog{})
	c.wait = 100 * time.Millisecond
	return newService(c, identity{Address: hci.Address{9, 9, 9, 9, 9, 9}}, out, func() time.Time { return time.Unix(1000, 0) })
}

// waiting is commands that wait, given one at a time.
type waiting struct{ cmds []btstate.Command }

func (w *waiting) Next() (btstate.Command, bool) {
	if len(w.cmds) == 0 {
		return btstate.Command{}, false
	}
	cmd := w.cmds[0]
	w.cmds = w.cmds[1:]
	return cmd, true
}

// runFor runs the service for a moment with these commands waiting.
func runFor(t *testing.T, s *service, d time.Duration, cmds ...btstate.Command) {
	t.Helper()
	ctx, cancel := context.WithTimeout(context.Background(), d)
	defer cancel()
	if err := s.run(ctx, &waiting{cmds: cmds}); err != nil {
		t.Fatal(err)
	}
}

func TestTheServiceTellsWhatItHears(t *testing.T) {
	out := &keptStatus{}
	fake := aRoom(&fakePeer{})
	runFor(t, served(fake, out), 450*time.Millisecond)
	want := "present 1\nenabled 1\naddress 09:09:09:09:09:09\ndevice 01:02:03:04:05:06 1 0 -56 0 Mouse\n"
	if len(out.texts) == 0 || out.texts[0] != want {
		t.Fatalf("%q", out.texts)
	}
	if len(out.texts) != 1 {
		t.Errorf("the same status was written %d times", len(out.texts))
	}
	last := fake.sent[len(fake.sent)-1]
	if fake.sentOps()[len(fake.sentOps())-1] != hci.OpLESetScanEnable || last[4] != 0 {
		t.Errorf("the radio was not left quiet: % x", last)
	}
}

func TestDisableAndEnable(t *testing.T) {
	out := &keptStatus{}
	s := served(aRoom(&fakePeer{}), out)
	runFor(t, s, 450*time.Millisecond, btstate.Command{Verb: btstate.VerbDisable})
	if !strings.Contains(out.last(), "enabled 0\n") || strings.Contains(out.last(), "device ") {
		t.Errorf("disabled: %q", out.last())
	}
	runFor(t, s, 450*time.Millisecond, btstate.Command{Verb: btstate.VerbEnable})
	if !strings.Contains(out.last(), "enabled 1\n") || !strings.Contains(out.last(), " Mouse\n") {
		t.Errorf("enabled again: %q", out.last())
	}
}

func TestVisitingADevice(t *testing.T) {
	out := &keptStatus{}
	p := &fakePeer{rounds: [][]byte{{att.OpReadByGroupResponse, 6, 1, 0, 7, 0, 0x00, 0x18, 8, 0, 0x0b, 0, 0x12, 0x18}}}
	fake := aRoom(p)
	s := served(fake, out)
	runFor(t, s, 400*time.Millisecond) // it is heard first
	runFor(t, s, 700*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: hci.Address{6, 5, 4, 3, 2, 1}})
	if !strings.Contains(out.last(), "note Mouse answered: 2 service(s). Pairing is not built yet.\n") {
		t.Errorf("%q", out.last())
	}
	after := fake.sent[indexOfOp(fake, hci.OpDisconnect)+1:]
	if len(after) < 2 || after[1][4] != 1 {
		t.Errorf("the search was not taken up again after the visit: % x", after)
	}
}

func TestVisitingADeviceNeverHeard(t *testing.T) {
	out := &keptStatus{}
	s := served(aRoom(&fakePeer{}), out)
	runFor(t, s, 450*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: hci.Address{7, 7, 7, 7, 7, 7}})
	if !strings.Contains(out.last(), "note connect: that device is not in range\n") {
		t.Errorf("%q", out.last())
	}
}

// indexOfOp is where in what was sent the last command `op` is.
func indexOfOp(f *fakeController, op hci.Opcode) int {
	at := -1
	for i, p := range f.sent {
		if p[0] == hci.KindCommand && p[1] == byte(op) && p[2] == byte(op>>8) {
			at = i
		}
	}
	return at
}
