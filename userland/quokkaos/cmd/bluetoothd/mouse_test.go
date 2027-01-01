package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// moved is one movement handed to the desktop.
type moved struct {
	dx, dy  int
	buttons uint8
	wheel   int
}

// keptPointer keeps every movement.
type keptPointer struct{ moves []moved }

func (k *keptPointer) Motion(dx, dy int, buttons uint8, wheel int) {
	k.moves = append(k.moves, moved{dx, dy, buttons, wheel})
}

// mousePeer is the pairing tests' device with a mouse's attributes behind
// it: a human-interface service at 0x10..0x1f holding the protocol switch
// (value 0x12) and the boot mouse report (value 0x14, its notify switch at
// 0x15). Once its notices are turned on it sends two reports and goes away.
type mousePeer struct {
	pairingPeer
	protocol []byte // what was written to the protocol switch
	noHID    bool   // it has no human-interface service
	// reportOnly: a mouse with no boot report. Its service holds the protocol switch (0x12), its report
	// map (0x14) and input report 2 (0x16, its notify switch at 0x17 and its reference at 0x18).
	reportOnly bool
}

// A report map of the kind a Bluetooth mouse gives: a keyboard-like report 1, then report 2 with sixteen
// buttons, X and Y of twelve bits and a wheel of eight.
var aReportMap = []byte{
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xc0,
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xa1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x95, 0x10, 0x75, 0x01, 0x81, 0x02,
	0x05, 0x01, 0x16, 0x01, 0xf8, 0x26, 0xff, 0x07, 0x75, 0x0c, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x06,
	0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06,
	0xc0, 0xc0,
}

// reportOnlyData is the report-only mouse's answers.
func (p *mousePeer) reportOnlyData(unit []byte, start uint16) [][]byte {
	switch unit[0] {
	case att.OpReadByTypeRequest:
		if start > 0x15 {
			return notFound(unit[0], start)
		}
		return [][]byte{fromPeer([]byte{att.OpReadByTypeResponse, 7, 0x11, 0, 0x06, 0x12, 0, 0x4e, 0x2a,
			0x13, 0, 0x02, 0x14, 0, 0x4b, 0x2a, 0x15, 0, 0x12, 0x16, 0, 0x4d, 0x2a})}
	case att.OpFindInfoRequest:
		return [][]byte{fromPeer([]byte{att.OpFindInfoResponse, 1, 0x17, 0, 0x02, 0x29, 0x18, 0, 0x08, 0x29})}
	case att.OpReadRequest:
		if start == 0x18 {
			return [][]byte{fromPeer([]byte{att.OpReadResponse, 2, 1})} // report 2, an input report
		}
		return [][]byte{fromPeer(append([]byte{att.OpReadResponse}, aReportMap[:22]...))}
	case att.OpReadBlobRequest:
		from := min(int(binary.LittleEndian.Uint16(unit[3:])), len(aReportMap))
		return [][]byte{fromPeer(append([]byte{att.OpReadBlobResponse}, aReportMap[from:min(from+22, len(aReportMap))]...))}
	case att.OpWriteCommand:
		p.protocol = bytes.Clone(unit[1:])
	case att.OpWriteRequest:
		return [][]byte{
			fromPeer([]byte{att.OpWriteResponse}),
			fromPeer([]byte{att.OpNotification, 0x16, 0, 0x01, 0x00, 0xfd, 0x5f, 0x00, 0x01, 0x00}), // left held, -3, 5, wheel 1
			fromPeer([]byte{att.OpNotification, 0x16, 0, 0x02, 0x00, 0x00}),                         // cut short: passed over
			{hci.KindEvent, hci.EventDisconnectionComplete, 4, 0, byte(peerHandle), 0, 0x13},
		}
	}
	return nil
}

func notFound(request byte, handle uint16) [][]byte {
	return [][]byte{fromPeer([]byte{att.OpError, request, byte(handle), byte(handle >> 8), att.CodeAttributeNotFound})}
}

func (p *mousePeer) data(packet []byte) [][]byte {
	if binary.LittleEndian.Uint16(packet[7:]) != l2cap.ChannelAttribute {
		return p.pairingPeer.data(packet)
	}
	unit := packet[5+l2cap.HeaderBytes:]
	start := binary.LittleEndian.Uint16(unit[1:])
	if p.reportOnly && unit[0] != att.OpReadByGroupRequest {
		return p.reportOnlyData(unit, start)
	}
	switch unit[0] {
	case att.OpReadByGroupRequest:
		return p.servicesFrom(start)
	case att.OpReadByTypeRequest:
		if start > 0x13 {
			return notFound(unit[0], start)
		}
		return [][]byte{fromPeer([]byte{att.OpReadByTypeResponse, 7, 0x11, 0, 0x06, 0x12, 0, 0x4e, 0x2a, 0x13, 0, 0x12, 0x14, 0, 0x33, 0x2a})}
	case att.OpFindInfoRequest:
		return [][]byte{fromPeer([]byte{att.OpFindInfoResponse, 1, 0x15, 0, 0x02, 0x29})}
	case att.OpWriteCommand:
		p.protocol = bytes.Clone(unit[1:])
	case att.OpWriteRequest:
		return p.reports()
	}
	return nil
}

func (p *mousePeer) servicesFrom(start uint16) [][]byte {
	if start > 1 {
		return notFound(att.OpReadByGroupRequest, start)
	}
	if p.noHID {
		return [][]byte{fromPeer([]byte{att.OpReadByGroupResponse, 6, 1, 0, 5, 0, 0x00, 0x18})}
	}
	return [][]byte{fromPeer([]byte{att.OpReadByGroupResponse, 6, 1, 0, 5, 0, 0x00, 0x18, 0x10, 0, 0x1f, 0, 0x12, 0x18})}
}

// reports answers the write that turns notices on, then two reports, a notice from elsewhere, and the link's end.
func (p *mousePeer) reports() [][]byte {
	return [][]byte{
		fromPeer([]byte{att.OpWriteResponse}),
		fromPeer([]byte{att.OpNotification, 0x14, 0, 0x01, 5, 0xfd}),
		fromPeer([]byte{att.OpNotification, 0x30, 0, 9, 9, 9}),
		fromPeer([]byte{att.OpNotification, 0x14, 0, 0x00, 0, 0, 0xff}),
		{hci.KindEvent, hci.EventDisconnectionComplete, 4, 0, byte(peerHandle), 0, 0x13},
	}
}

// aRoomWith is a controller with this mouse advertising in range.
func aRoomWith(p *mousePeer) *fakeController {
	fake := &fakeController{data: p.data}
	fake.answer = func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLESetScanEnable && parameters[0] == 1 {
			return [][]byte{complete(op, 0), aNamedReport}
		}
		return p.commands(op, parameters)
	}
	return fake
}

var theMouse = hci.Address{6, 5, 4, 3, 2, 1}

func TestAMouseIsPairedAndUsed(t *testing.T) {
	out, bonds, pointer := &keptStatus{}, &keptBonds{saved: map[hci.Address]smp.Bond{}}, &keptPointer{}
	p := &mousePeer{}
	s := served(aRoomWith(p), out)
	s.bonds, s.random, s.pointer = bonds, fixedRandom{}, pointer
	runFor(t, s, 400*time.Millisecond)
	runFor(t, s, 900*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: theMouse})
	want := []moved{{dx: 5, dy: -3, buttons: 1}, {wheel: -1}}
	if len(pointer.moves) < 2 || len(pointer.moves)%2 != 0 || pointer.moves[0] != want[0] || pointer.moves[1] != want[1] { // it may be gone back to once more by itself
		t.Fatalf("what reached the pointer: %+v", pointer.moves)
	}
	if !bytes.Equal(p.protocol, []byte{0x12, 0, 0}) {
		t.Errorf("the boot protocol was not chosen: % x", p.protocol)
	}
	if !bonds.Has(theMouse) || !strings.Contains(out.last(), "note Mouse is no longer connected.\n") {
		t.Errorf("after it went away: %q", out.last())
	}
	connected := false
	for _, text := range out.texts {
		connected = connected || strings.Contains(text, " -56 3 Mouse\n") // paired and connected
	}
	if !connected {
		t.Errorf("it was never shown as connected: %q", out.texts)
	}
}

// A mouse that offers no boot report is read through its own report map.
func TestAMouseWithNoBootReportIsReadThroughItsReportMap(t *testing.T) {
	out, bonds, pointer := &keptStatus{}, &keptBonds{saved: map[hci.Address]smp.Bond{}}, &keptPointer{}
	p := &mousePeer{reportOnly: true}
	s := served(aRoomWith(p), out)
	s.bonds, s.random, s.pointer = bonds, fixedRandom{}, pointer
	runFor(t, s, 400*time.Millisecond)
	runFor(t, s, 900*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: theMouse})
	if len(pointer.moves) == 0 || pointer.moves[0] != (moved{dx: -3, dy: 5, buttons: 1, wheel: 1}) {
		t.Fatalf("what reached the pointer: %+v; the note: %q", pointer.moves, out.last())
	}
	for _, m := range pointer.moves {
		if m != pointer.moves[0] {
			t.Fatalf("a report cut short reached the pointer: %+v", pointer.moves)
		}
	}
	if !bytes.Equal(p.protocol, []byte{0x12, 0, 1}) {
		t.Errorf("the report protocol was not chosen: % x", p.protocol)
	}
}

// A paired mouse that is heard again is taken up without being asked, and not paired a second time.
func TestAPairedMouseComesBackByItself(t *testing.T) {
	out, pointer := &keptStatus{}, &keptPointer{}
	bonds := &keptBonds{saved: map[hci.Address]smp.Bond{theMouse: {HasLongTermKey: true, EDIV: 0x1234, KeySize: 16}}}
	p := &mousePeer{}
	fake := aRoomWith(p)
	s := served(fake, out)
	s.bonds, s.random, s.pointer = bonds, fixedRandom{}, pointer
	runFor(t, s, 1200*time.Millisecond) // nobody asks
	if len(pointer.moves) != 2 {
		t.Fatalf("its movement: %+v; the note: %q", pointer.moves, out.last())
	}
	if p.request != nil {
		t.Error("it was paired again though its keys were kept")
	}
	if p.encrypted != 1 || !bytes.Equal(p.stk[:2], make([]byte, 2)) && p.stk == nil {
		t.Errorf("the link was encrypted %d time(s)", p.encrypted)
	}
	tries := 0
	for _, op := range fake.sentOps() {
		if op == hci.OpLECreateConnection {
			tries++
		}
	}
	if tries != 1 {
		t.Errorf("gone to %d time(s) in 1.2 s: once, then left alone for a while", tries)
	}
}

func TestADeviceThatIsNoMouse(t *testing.T) {
	out := &keptStatus{}
	s := served(aRoomWith(&mousePeer{noHID: true}), out)
	s.bonds, s.random, s.pointer = &keptBonds{saved: map[hci.Address]smp.Bond{}}, fixedRandom{}, &keptPointer{}
	runFor(t, s, 400*time.Millisecond)
	runFor(t, s, 900*time.Millisecond, btstate.Command{Verb: btstate.VerbConnect, Address: theMouse})
	if !strings.Contains(out.last(), "the device offers no mouse this stack can use yet") {
		t.Errorf("%q", out.last())
	}
}

func TestMotionOf(t *testing.T) {
	buttons, dx, dy, wheel, ok := motionOf([]byte{0xff, 0x7f, 0x80, 0x02})
	if !ok || buttons != 7 || dx != 127 || dy != -128 || wheel != 2 {
		t.Errorf("%d %d %d %d %v", buttons, dx, dy, wheel, ok)
	}
	if _, _, _, wheel, ok = motionOf([]byte{0, 1, 2}); !ok || wheel != 0 {
		t.Errorf("three bytes: wheel %d, %v", wheel, ok)
	}
	if _, _, _, _, ok = motionOf([]byte{0, 1}); ok {
		t.Error("two bytes were taken for a report")
	}
}

func TestBootMouseOf(t *testing.T) {
	found := []att.Characteristic{
		{Declared: 0x11, Properties: 0x06, Value: 0x12, Name: att.UUID{0x4e, 0x2a}},
		{Declared: 0x13, Properties: 0x12, Value: 0x14, Name: att.UUID{0x33, 0x2a}},
		{Declared: 0x16, Properties: 0x02, Value: 0x17, Name: att.UUID{0x4a, 0x2a}},
	}
	report, mode, end, ok := bootMouseOf(found, 0x1f)
	if !ok || report.Value != 0x14 || mode != 0x12 || end != 0x15 {
		t.Errorf("%+v %x %x %v", report, mode, end, ok)
	}
	if _, _, end, ok = bootMouseOf(found[:2], 0x1f); !ok || end != 0x1f {
		t.Errorf("the last characteristic runs to the service's end: %x %v", end, ok)
	}
	found[1].Properties = 0x02 // it cannot send its value unasked
	if _, _, _, ok = bootMouseOf(found, 0x1f); ok {
		t.Error("a report without notices was taken")
	}
	if _, _, ok = hidRange([]att.Service{{Start: 1, End: 5, Name: att.UUID{0x00, 0x18}}}); ok {
		t.Error("a device without the service was taken for one with it")
	}
}

func TestEncryptRefused(t *testing.T) {
	p := &pairingPeer{}
	l, fake := linkedTo(t, p)
	fake.answer = func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLEStartEncryption {
			return [][]byte{status(op, 0), {hci.KindEvent, hci.EventEncryptionChange, 4, 0x06, byte(peerHandle), 0, 0}}
		}
		return p.commands(op, parameters)
	}
	if err := l.encrypt(context.Background(), smp.Bond{}); !errors.Is(err, errNotEncrypted) {
		t.Errorf("%v", err)
	}
}

func BenchmarkMotionOf(b *testing.B) {
	report := []byte{1, 5, 0xfd, 0}
	for b.Loop() {
		_, _, _, _, _ = motionOf(report)
	}
}
