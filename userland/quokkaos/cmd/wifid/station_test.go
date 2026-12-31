package main

import (
	"encoding/binary"
	"errors"
	"io"
	"log"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
)

var le = binary.LittleEndian

// message is one message as the firmware sends it.
func message(id uint16, params []byte) []byte {
	out := make([]byte, 16+len(params))
	le.PutUint16(out[0:], uint16(len(out)-4))
	out[2] = 0x11
	le.PutUint16(out[4:], id)
	le.PutUint16(out[10:], uint16(len(params)))
	copy(out[16:], params)
	return out
}

// beacon is a scan result for a network of this name, heard this strongly.
func beacon(name string, bssid byte, rssi int8) []byte {
	frame := make([]byte, 36)
	frame[16] = bssid
	frame = append(frame, 0, byte(len(name)))
	frame = append(frame, name...)
	p := make([]byte, 12)
	le.PutUint16(p[0:], uint16(len(frame)))
	le.PutUint16(p[4:], 2437)
	p[9] = byte(rssi)
	return message(aicfmac.MsgScanResult, append(p, frame...))
}

// adapter is a running firmware behind the device: it answers each request
// with its confirmation, and a scan with what it "hears".
type adapter struct {
	inbox   []packet
	revWord uint32
	asked   []uint16
	gone    bool
}

func (a *adapter) Write(to byte, t []byte) error {
	id := le.Uint16(t[8:])
	a.asked = append(a.asked, id)
	if to != toMessages {
		return errors.New("a message on the data endpoint")
	}
	answer := map[uint16][]byte{aicfmac.MsgStackStart: {1, 0}, aicfmac.MsgFirmwareName: {2, 'f', 'w'},
		aicfmac.MsgGetAddress: {2, 0, 0, 0, 0, 9}, aicfmac.MsgAddInterface: {0, 0}, aicboot.MsgRead: make([]byte, 8)}[id]
	if id == aicboot.MsgRead && le.Uint32(t[16:]) == aicboot.AddrRevision {
		le.PutUint32(answer[4:], a.revWord)
	}
	if id == aicfmac.MsgScanStart {
		a.inbox = append(a.inbox, packet{kind: packetBytes, bytes: message(aicfmac.MsgScanAccepted, nil)},
			packet{kind: packetBytes, bytes: beacon("far", 1, -80)}, packet{kind: packetBytes, bytes: beacon("near", 2, -40)},
			packet{kind: packetBytes, bytes: beacon("far", 1, -70)}, packet{kind: packetBytes, bytes: message(aicfmac.MsgScanDone, []byte{0, 0, 3})})
		return nil
	}
	a.inbox = append(a.inbox, packet{kind: packetBytes, bytes: message(id+1, answer)})
	return nil
}

func (a *adapter) Read(time.Duration) (packet, error) {
	if a.gone {
		return packet{kind: packetWent}, nil
	}
	if len(a.inbox) == 0 {
		return packet{}, errNothingCame
	}
	p := a.inbox[0]
	a.inbox = a.inbox[1:]
	return p, nil
}

func (a *adapter) Close() error { return nil }

func TestBringUpAndScan(t *testing.T) {
	a := &adapter{revWord: 0x00030000}
	m := &messenger{dev: a}
	b, err := aicfmac.BringUp(m, nil)
	if err != nil || b.Firmware != "fw" || b.Address[5] != 9 {
		t.Fatalf("%+v %v", b, err)
	}
	nets, err := scan(m, b)
	if err != nil || len(nets) != 2 || nets[0].SSID != "near" || nets[1].SSID != "far" || nets[1].RSSI != -70 {
		t.Fatalf("%+v %v", nets, err)
	}
	quiet := log.New(io.Discard, "", 0)
	m2, b2, err := bringUp(&adapter{revWord: 0x00030000}, noFiles{}, quiet)
	if err != nil || listNetworks(m2, b2, quiet) != nil {
		t.Fatal(err)
	}
}

func TestAChipThatNeedsMendingAndHasNoFile(t *testing.T) {
	a := &adapter{revWord: 0x00070000}
	a.inbox = nil
	m := &messenger{dev: a}
	if fix, err := chipFix(m, noFiles{}); err != nil || fix != nil {
		t.Fatalf("a chip of sub-revision 0: %v %v", fix, err) // the fake's word at address 4 is 0
	}
}

func TestTheMessengerKeepsWhatComesUnasked(t *testing.T) {
	a := &adapter{}
	a.inbox = []packet{{kind: packetCame, product: productRunning}, {kind: packetBytes, bytes: message(0x0044, []byte{1})}}
	m := &messenger{dev: a}
	if _, err := m.Ask(aicfmac.Reset(), aicfmac.MsgReset+1); err != nil {
		t.Fatal(err)
	}
	if r, ok := m.pull(0x0044); !ok || len(r.Params) != 1 {
		t.Fatalf("the indication was lost: %+v", m.kept)
	}
	if _, ok := m.pull(0x0044); ok {
		t.Fatal("pulled twice")
	}
}

func TestTheMessengerStopsWhenNothingComesOrTheAdapterGoes(t *testing.T) {
	silent := &messenger{dev: &fakeDevice{}}
	if _, err := silent.Ask(aicfmac.Reset(), 1); !errors.Is(err, errNothingCame) {
		t.Fatalf("a silent adapter: %v", err)
	}
	if _, err := (&messenger{dev: &adapter{gone: true}}).Ask(aicfmac.Reset(), 99); !errors.Is(err, errNoAdapter) {
		t.Fatalf("an adapter that went: %v", err)
	}
	if _, _, err := bringUp(&fakeDevice{}, noFiles{}, log.New(io.Discard, "", 0)); err == nil {
		t.Fatal("a silent adapter was brought up")
	}
}
