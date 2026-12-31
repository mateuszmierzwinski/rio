package main

import (
	"context"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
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

// keptBonds keeps bonds in memory.
type keptBonds struct{ saved map[hci.Address]smp.Bond }

func (k *keptBonds) Save(a hci.Address, b smp.Bond) error {
	k.saved[a] = b
	return nil
}

func (k *keptBonds) Load(a hci.Address) (smp.Bond, bool) {
	b, ok := k.saved[a]
	return b, ok
}

func (k *keptBonds) Has(a hci.Address) bool {
	_, ok := k.saved[a]
	return ok
}

// fixedRandom gives the same sixteen bytes every time: the pairing tests' own.
type fixedRandom struct{}

func (fixedRandom) Key() (smp.Key, error) { return ourRandom, nil }

// aRoomWithAMouse is a controller with the pairing tests' mouse advertising in range.
func aRoomWithAMouse(p *pairingPeer) *fakeController {
	fake := &fakeController{data: p.data}
	fake.answer = func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLESetScanEnable && parameters[0] == 1 {
			return [][]byte{complete(op, 0), aNamedReport}
		}
		return p.commands(op, parameters)
	}
	return fake
}

func TestVisitingADevicePairsWithItOnce(t *testing.T) {
	out, bonds := &keptStatus{}, &keptBonds{saved: map[hci.Address]smp.Bond{}}
	fake := aRoomWithAMouse(&pairingPeer{})
	s := served(fake, out)
	s.bonds, s.random = bonds, fixedRandom{}
	mouse := hci.Address{6, 5, 4, 3, 2, 1}
	runFor(t, s, 400*time.Millisecond) // it is heard first
	runFor(t, s, 700*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: mouse})
	if !strings.Contains(out.last(), " -56 2 Mouse\n") || !strings.Contains(out.last(), "there is no desktop pointer to move") {
		t.Fatalf("paired, and nowhere to use it: %q", out.last())
	}
	if bond := bonds.saved[mouse]; !bond.HasLongTermKey || bond.EDIV != 0x1234 {
		t.Errorf("what was kept: %+v", bond)
	}
	runFor(t, s, 700*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: mouse})
	asked := 0
	for _, packet := range fake.sent {
		if packet[0] == hci.KindData && len(packet) > 9 && packet[7] == 6 && packet[9] == smp.OpPairingRequest {
			asked++
		}
	}
	if asked != 1 {
		t.Errorf("pairing was asked for %d time(s): once, then its kept keys are used", asked)
	}
}

// A device that says nothing to the pairing is given up on, and said so; a service with no place for keys pairs with nobody.
func TestVisitsThatDoNotPair(t *testing.T) {
	out := &keptStatus{}
	s := served(aRoom(&fakePeer{}), out)
	s.bonds, s.random = &keptBonds{saved: map[hci.Address]smp.Bond{}}, fixedRandom{}
	s.c.pairs = 150 * time.Millisecond
	runFor(t, s, 400*time.Millisecond)
	runFor(t, s, 900*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: hci.Address{6, 5, 4, 3, 2, 1}})
	if !strings.Contains(out.last(), "note connect: pairing: the controller did not answer\n") {
		t.Errorf("a silent device: %q", out.last())
	}
	bare := served(aRoom(&fakePeer{}), out)
	runFor(t, bare, 400*time.Millisecond)
	runFor(t, bare, 700*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: hci.Address{6, 5, 4, 3, 2, 1}})
	if !strings.Contains(out.last(), "this service cannot pair") {
		t.Errorf("no place for keys: %q", out.last())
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

// Switching Bluetooth on, and asking for a search, both look for devices
// afresh: the status says a search is going on, and what is heard is listed.
func TestEnablingAndSearchingLookForDevices(t *testing.T) {
	for _, verb := range []string{btstate.VerbEnable, btstate.VerbSearch} {
		out := &keptStatus{}
		fake := aRoom(&fakePeer{})
		s := served(fake, out)
		runFor(t, s, 450*time.Millisecond, btstate.Command{Verb: btstate.VerbDisable}, btstate.Command{Verb: verb})
		if last := out.last(); !strings.Contains(last, "enabled 1\n") || !strings.Contains(last, "searching 1\n") || !strings.Contains(last, " Mouse\n") {
			t.Errorf("%s: %q", verb, last)
		}
		s.now = func() time.Time { return time.Now().Add(searchFor + time.Second) }
		s.until = time.Now()
		runFor(t, s, 450*time.Millisecond)
		if last := out.last(); strings.Contains(last, "searching") || !strings.Contains(last, " Mouse\n") {
			t.Errorf("%s, the search over: %q", verb, last)
		}
	}
}

func TestSwitchingOffEndsASearch(t *testing.T) {
	out := &keptStatus{}
	s := served(aRoom(&fakePeer{}), out)
	runFor(t, s, 450*time.Millisecond, btstate.Command{Verb: btstate.VerbSearch}, btstate.Command{Verb: btstate.VerbDisable})
	if last := out.last(); strings.Contains(last, "searching") || !strings.Contains(last, "enabled 0\n") {
		t.Errorf("%q", last)
	}
}
