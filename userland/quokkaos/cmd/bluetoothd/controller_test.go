package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"io/fs"
	"slices"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rtlbt"
)

// fakeController is a controller on the other side of the transport: it
// answers each command as `answer` says, and keeps what it was sent.
type fakeController struct {
	sent    [][]byte
	waiting [][]byte
	flood   []byte // when set, this packet is always waiting: a room full of advertisers
	answer  func(op hci.Opcode, parameters []byte) [][]byte
	data    func(d []byte) [][]byte // what the other device sends back for one data packet; nil: nothing
}

func (f *fakeController) Send(packet []byte) error {
	f.sent = append(f.sent, bytes.Clone(packet))
	if packet[0] == hci.KindData {
		if f.data != nil {
			f.waiting = append(f.waiting, f.data(packet)...)
		}
		return nil
	}
	op := hci.Opcode(binary.LittleEndian.Uint16(packet[1:]))
	f.waiting = append(f.waiting, f.answer(op, packet[4:])...)
	return nil
}

func (f *fakeController) Receive(ctx context.Context) ([]byte, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if f.flood != nil {
		return f.flood, nil
	}
	if len(f.waiting) == 0 {
		<-ctx.Done()
		return nil, ctx.Err()
	}
	packet := f.waiting[0]
	f.waiting = f.waiting[1:]
	return packet, nil
}

// sentOps is the commands the fake was sent, in order.
func (f *fakeController) sentOps() []hci.Opcode {
	var ops []hci.Opcode
	for _, p := range f.sent {
		if p[0] != hci.KindCommand {
			continue
		}
		ops = append(ops, hci.Opcode(binary.LittleEndian.Uint16(p[1:])))
	}
	return ops
}

// complete is a Command Complete event for `op` with status 0 and `ret`.
func complete(op hci.Opcode, status byte, ret ...byte) []byte {
	p := []byte{hci.KindEvent, hci.EventCommandComplete, byte(4 + len(ret)), 1, byte(op), byte(op >> 8), status}
	return append(p, ret...)
}

type fakeFirmware map[string][]byte

func (f fakeFirmware) Read(name string) ([]byte, error) {
	if data, ok := f[name]; ok {
		return data, nil
	}
	return nil, fs.ErrNotExist
}

type quietLog struct{ lines int }

func (q *quietLog) Printf(string, ...any) { q.lines++ }

var (
	romVersion     = []byte{10, 0x0b, 0x00, 10, 0x5d, 0x00, 0x61, 0x87}
	patchedVersion = []byte{10, 0xc6, 0xdf, 10, 0x5d, 0x00, 0x22, 0xd9}
	otherMaker     = []byte{9, 0x00, 0x10, 9, 0x0f, 0x00, 0x0e, 0x21}
	anAddress      = []byte{1, 2, 3, 4, 5, 6}
)

// plainAnswers is a controller that needs no patch.
func plainAnswers(op hci.Opcode, _ []byte) [][]byte {
	switch op {
	case hci.OpReadLocalVersion:
		return [][]byte{complete(op, 0, otherMaker...)}
	case hci.OpReadAddress:
		return [][]byte{complete(op, 0, anAddress...)}
	}
	return [][]byte{complete(op, 0)}
}

// realtek is a Realtek controller in its ROM state that takes a patch: it
// reports the patched version once the last piece came.
type realtek struct {
	pieces   [][]byte
	patched  bool
	stubborn bool // never leaves its ROM state
}

func (r *realtek) answers(op hci.Opcode, parameters []byte) [][]byte {
	switch op {
	case hci.OpReadLocalVersion:
		if r.patched && !r.stubborn {
			return [][]byte{complete(op, 0, patchedVersion...)}
		}
		return [][]byte{complete(op, 0, romVersion...)}
	case rtlbt.OpROMVersion:
		return [][]byte{complete(op, 0, 1)}
	case rtlbt.OpDownload:
		r.pieces = append(r.pieces, bytes.Clone(parameters))
		r.patched = parameters[0]&0x80 != 0
		return [][]byte{complete(op, 0, parameters[0])}
	case hci.OpReadAddress:
		return [][]byte{complete(op, 0, anAddress...)}
	}
	return [][]byte{complete(op, 0)}
}

// aPatchFile is a file in the maker's layout for project 14 with patches of 300 and 600 bytes for ROM versions 0 and 1.
func aPatchFile() []byte {
	f := append([]byte("Realtech"), 0x22, 0xd9, 0xc6, 0xdf, 2, 0, 1, 0, 2, 0)
	f = binary.LittleEndian.AppendUint16(f, 300)
	f = binary.LittleEndian.AppendUint16(f, 600)
	f = binary.LittleEndian.AppendUint32(f, 30)
	f = binary.LittleEndian.AppendUint32(f, 330)
	f = append(f, bytes.Repeat([]byte{0xa0}, 300)...)
	f = append(f, bytes.Repeat([]byte{0xa1}, 600)...)
	return append(f, 0, 0, 0, 0, 0xff, 14, 1, 0, 0x51, 0x04, 0xfd, 0x77)
}

func TestBringUpAControllerThatNeedsNoPatch(t *testing.T) {
	fake := &fakeController{answer: plainAnswers}
	id, err := newController(fake, fakeFirmware{}, &quietLog{}).bringUp(context.Background())
	if err != nil || id.Chip != "" || id.Address != (hci.Address{1, 2, 3, 4, 5, 6}) || id.Version.Manufacturer != 0x000f {
		t.Fatalf("%+v, %v", id, err)
	}
	want := []hci.Opcode{hci.OpReset, hci.OpReadLocalVersion, hci.OpSetEventMask, hci.OpLESetEventMask, hci.OpReadAddress}
	if got := fake.sentOps(); !slices.Equal(got, want) {
		t.Errorf("sent %04x", got)
	}
}

func TestBringUpPatchesARealtekController(t *testing.T) {
	chip := &realtek{}
	fake := &fakeController{answer: chip.answers}
	fw := fakeFirmware{"rtl_bt/rtl8761bu_fw.bin": aPatchFile(), "rtl_bt/rtl8761bu_config.bin": {0x55, 0xab, 0x23, 0x87, 0, 0}}
	log := &quietLog{}
	id, err := newController(fake, fw, log).bringUp(context.Background())
	if err != nil || id.Chip != "RTL8761B" || id.Version.LMPSubversion != 0xd922 {
		t.Fatalf("%+v, %v", id, err)
	}
	if len(chip.pieces) != 3 || chip.pieces[0][0] != 0 || chip.pieces[1][0] != 1 || chip.pieces[2][0] != 0x82 {
		t.Fatalf("%d pieces", len(chip.pieces))
	}
	all := append(append(bytes.Clone(chip.pieces[0][1:]), chip.pieces[1][1:]...), chip.pieces[2][1:]...)
	if len(all) != 606 || all[0] != 0xa1 || !bytes.Equal(all[596:600], []byte{0x22, 0xd9, 0xc6, 0xdf}) || all[600] != 0x55 {
		t.Errorf("what was sent: %d bytes, ending % x", len(all), all[590:])
	}
	ops := fake.sentOps()
	if ops[len(ops)-4] != hci.OpReset || ops[len(ops)-1] != hci.OpReadAddress || log.lines != 1 {
		t.Errorf("after the patch: %04x, %d log line(s)", ops[len(ops)-4:], log.lines)
	}
}

func TestBringUpWithoutTheConfigurationFile(t *testing.T) {
	chip := &realtek{}
	fw := fakeFirmware{"rtl_bt/rtl8761bu_fw.bin": aPatchFile()}
	if _, err := newController(&fakeController{answer: chip.answers}, fw, &quietLog{}).bringUp(context.Background()); err != nil {
		t.Fatal(err)
	}
	if len(chip.pieces) != 3 || len(chip.pieces[2]) != 1+600-2*rtlbt.FragmentBytes {
		t.Errorf("%d pieces, the last of %d", len(chip.pieces), len(chip.pieces[len(chip.pieces)-1]))
	}
}

func TestBringUpFailures(t *testing.T) {
	wrongProject := aPatchFile()
	wrongProject[len(wrongProject)-7] = 8
	for name, tc := range map[string]struct {
		chip *realtek
		fw   fakeFirmware
		want error
	}{
		"no patch file":           {&realtek{}, fakeFirmware{}, fs.ErrNotExist},
		"a file for another chip": {&realtek{}, fakeFirmware{"rtl_bt/rtl8761bu_fw.bin": wrongProject}, rtlbt.ErrWrongProject},
		"not a patch file":        {&realtek{}, fakeFirmware{"rtl_bt/rtl8761bu_fw.bin": []byte("hello")}, rtlbt.ErrNotAPatchFile},
		"it stays in its ROM":     {&realtek{stubborn: true}, fakeFirmware{"rtl_bt/rtl8761bu_fw.bin": aPatchFile()}, errStillInROM},
	} {
		_, err := newController(&fakeController{answer: tc.chip.answers}, tc.fw, &quietLog{}).bringUp(context.Background())
		if !errors.Is(err, tc.want) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestAskRefusedAndUnanswered(t *testing.T) {
	refuse := func(op hci.Opcode, _ []byte) [][]byte { return [][]byte{complete(op, 0x0c)} }
	c := newController(&fakeController{answer: refuse}, fakeFirmware{}, &quietLog{})
	var refused refusedError
	if _, err := c.ask(context.Background(), hci.OpReset, nil); !errors.As(err, &refused) || refused.status != 0x0c {
		t.Errorf("refused: %v", err)
	}
	silent := func(hci.Opcode, []byte) [][]byte {
		return [][]byte{{hci.KindData, 1, 2, 0, 0}, {hci.KindEvent, 0x3e, 9}}
	}
	c = newController(&fakeController{answer: silent}, fakeFirmware{}, &quietLog{})
	c.wait = 20 * time.Millisecond
	if _, err := c.ask(context.Background(), hci.OpReset, nil); !errors.Is(err, errNoAnswer) {
		t.Errorf("no answer: %v", err)
	}
	if _, err := c.ask(context.Background(), hci.OpReset, make([]byte, 300)); !errors.Is(err, hci.ErrTooLong) {
		t.Errorf("too long: %v", err)
	}
}

func TestAskLetsOtherAnswersAndEventsGoBy(t *testing.T) {
	report := []byte{hci.KindEvent, hci.EventLEMeta, 12, hci.SubeventAdvertisingReport, 1, 0, 0, 1, 2, 3, 4, 5, 6, 0, 0xc0}
	answers := func(op hci.Opcode, _ []byte) [][]byte {
		return [][]byte{report, complete(hci.OpReadAddress, 0, anAddress...), complete(op, 0, 7)}
	}
	c := newController(&fakeController{answer: answers}, fakeFirmware{}, &quietLog{})
	others := 0
	c.other = func(hci.Event) { others++ }
	ret, err := c.ask(context.Background(), hci.OpReset, nil)
	if err != nil || !bytes.Equal(ret, []byte{7}) || others != 1 {
		t.Errorf("% x, %v, %d other event(s)", ret, err, others)
	}
}

func TestListenCountsWhatAnswers(t *testing.T) {
	report := func(last byte) []byte {
		return []byte{hci.KindEvent, hci.EventLEMeta, 12, hci.SubeventAdvertisingReport, 1, 0, 0, 1, 2, 3, 4, 5, last, 0, 0xc0}
	}
	found := []byte{hci.KindEvent, hci.EventInquiryResultRSSI, 1, 1}
	answers := func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLESetScanEnable && parameters[0] == 1 {
			return [][]byte{complete(op, 0), report(6), report(6), report(7), found}
		}
		if op == hci.OpInquiry {
			return [][]byte{{hci.KindEvent, hci.EventCommandStatus, 4, 0, 1, byte(op), byte(op >> 8)}}
		}
		return [][]byte{complete(op, 0)}
	}
	fake := &fakeController{answer: answers}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	h, err := c.listen(context.Background(), 30*time.Millisecond)
	if err != nil || h.Advertisements != 3 || h.Advertisers != 2 || h.Classic != 1 {
		t.Fatalf("%+v, %v", h, err)
	}
	last := fake.sent[len(fake.sent)-1]
	if hci.Opcode(binary.LittleEndian.Uint16(last[1:])) != hci.OpLESetScanEnable || last[4] != 0 {
		t.Errorf("the scan was not turned off: % x", last)
	}
}

func TestListenStopsWhenACommandIsRefused(t *testing.T) {
	refuse := func(op hci.Opcode, _ []byte) [][]byte {
		if op == hci.OpLESetScanParameters {
			return [][]byte{complete(op, 0x12)}
		}
		return [][]byte{complete(op, 0)}
	}
	var refused refusedError
	_, err := newController(&fakeController{answer: refuse}, fakeFirmware{}, &quietLog{}).listen(context.Background(), time.Second)
	if !errors.As(err, &refused) || refused.op != hci.OpLESetScanParameters {
		t.Errorf("%v", err)
	}
}

// A controller that reports without pause (a room full of advertisers) does not keep listen past its time.
func TestListenEndsUnderAFlood(t *testing.T) {
	fake := &fakeController{answer: func(op hci.Opcode, _ []byte) [][]byte { return [][]byte{complete(op, 0)} }}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	c.wait = 50 * time.Millisecond
	fake.flood = []byte{hci.KindEvent, hci.EventLEMeta, 12, hci.SubeventAdvertisingReport, 1, 0, 0, 1, 2, 3, 4, 5, 6, 0, 0xc0}
	began := time.Now()
	h, err := c.listen(context.Background(), 30*time.Millisecond)
	if time.Since(began) > 2*time.Second || h.Advertisements == 0 || h.Advertisers != 1 {
		t.Fatalf("%+v after %s, %v", h, time.Since(began), err)
	}
	if !errors.Is(err, errNoAnswer) {
		t.Errorf("turning the scan off under a flood that never answers: %v", err)
	}
}
