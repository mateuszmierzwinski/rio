package main

import (
	"bytes"
	"context"
	"errors"
	"io"
	"log"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

// network is an access point behind a running adapter: it lets the station
// in, does its side of the key handshake, and then stays or drops it.
type network struct {
	adapter
	psk         [32]byte
	station     wpa.Address
	bssid       wpa.Address
	anonce      wpa.Nonce
	kck, kek    wpa.Key
	replay      uint64
	keys        int  // keys the station installed
	open        bool // the port
	linkUps     [][]byte
	linkDowns   int
	drops       bool // once joined, the access point drops the station
	disconnects int
}

func newNetwork(t *testing.T, passphrase string) *network {
	t.Helper()
	psk, err := wpa.PSK(passphrase, "Home net")
	if err != nil {
		t.Fatal(err)
	}
	n := &network{psk: psk, station: wpa.Address{2, 0, 0, 0, 0, 9}, bssid: wpa.Address{7, 7, 7, 7, 7, 7}, anonce: wpa.Nonce{5}}
	n.revWord = 0x00030000
	n.inbox = []packet{{kind: packetCame, product: productRunning}}
	return n
}

// fromAP wraps a key frame as the data unit the firmware would hand up.
func (n *network) fromAP(eapol []byte) packet {
	frame := make([]byte, 24)
	frame[0], frame[1] = 0x08, 0x02
	copy(frame[4:], n.station[:])
	copy(frame[16:], n.bssid[:])
	frame = append(frame, 0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e)
	frame = append(frame, eapol...)
	u := make([]byte, 60)
	le.PutUint16(u, uint16(len(frame)))
	u[48] = 1 << 6
	return packet{kind: packetBytes, bytes: append(u, frame...)}
}

func (n *network) keyFrame(info uint16, data []byte, signed bool) []byte {
	n.replay++
	f := wpa.BuildFrame(info, n.replay, n.anonce, data, n.kck)
	if !signed {
		copy(f[81:97], make([]byte, 16))
	}
	return f
}

// takeEAPOL is the access point's side: the second message brings the
// third, the fourth ends the handshake.
func (n *network) takeEAPOL(eapol []byte) {
	f, err := wpa.ParseFrame(eapol)
	if err != nil {
		return
	}
	if f.Info&(1<<9) != 0 { // secure: the fourth message
		return
	}
	n.kck, n.kek, _ = wpa.PairwiseKeys(n.psk, n.bssid, n.station, n.anonce, f.Nonce)
	if !f.ProvenBy(n.kck) {
		return // the wrong password: the access point says nothing more
	}
	gtk := append(bytes.Clone(wpa.RSNElement), 0xdd, 22, 0, 0x0f, 0xac, 1, 1, 0)
	gtk = append(gtk, bytes.Repeat([]byte{0xab}, 16)...)
	gtk = append(gtk, 0xdd)
	for len(gtk)%8 != 0 {
		gtk = append(gtk, 0)
	}
	n.inbox = append(n.inbox, n.fromAP(n.keyFrame(0x13ca, wpa.Wrap(n.kek, gtk), true)))
}

func (n *network) Write(to byte, t []byte) error {
	switch to {
	case linkUp:
		n.linkUps = append(n.linkUps, t)
		if n.drops {
			n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(aicfmac.MsgDisconnected, make([]byte, 6))})
		}
		return nil
	case linkDown:
		n.linkDowns++
		return nil
	case toData:
		n.takeEAPOL(t[32:])
		return nil
	}
	switch id := le.Uint16(t[8:]); id {
	case aicfmac.MsgScanStart:
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(aicfmac.MsgScanAccepted, nil)},
			packet{kind: packetBytes, bytes: secured("Home net", n.bssid)}, packet{kind: packetBytes, bytes: message(aicfmac.MsgScanDone, nil)})
	case aicfmac.MsgConnect:
		ind := make([]byte, 20)
		copy(ind[2:], n.bssid[:])
		ind[10], ind[12] = 4, 1
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(id+1, []byte{0})},
			packet{kind: packetBytes, bytes: message(aicfmac.MsgConnected, ind)}, n.fromAP(n.keyFrame(0x008a, nil, false)))
	case aicfmac.MsgKeyAdd:
		n.keys++
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(id+1, []byte{0, 1})})
	case aicfmac.MsgControlPort:
		n.open = t[17] == 1
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(id+1, nil)})
	case aicfmac.MsgDisconnect:
		n.disconnects++
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(id+1, nil)})
	case aicfmac.MsgGetAddress:
		n.inbox = append(n.inbox, packet{kind: packetBytes, bytes: message(id+1, n.station[:])})
	default:
		return n.adapter.Write(to, t)
	}
	return nil
}

// secured is a scan result for a WPA2 network of this name.
func secured(name string, bssid wpa.Address) []byte {
	frame := make([]byte, 36)
	copy(frame[16:], bssid[:])
	frame[34] = 0x10
	frame = append(frame, 0, byte(len(name)))
	frame = append(frame, name...)
	frame = append(frame, wpa.RSNElement...)
	p := make([]byte, 12)
	le.PutUint16(p[0:], uint16(len(frame)))
	le.PutUint16(p[4:], 5220)
	p[6], p[9] = 1, 0xc8
	return message(aicfmac.MsgScanResult, append(p, frame...))
}

type oneKey struct {
	psk [32]byte
	err error
}

func (k oneKey) Save(string, [32]byte) error   { return nil }
func (k oneKey) Load(string) ([32]byte, error) { return k.psk, k.err }

type fixedRandom struct{}

func (fixedRandom) Fill(b []byte) error {
	for i := range b {
		b[i] = byte(i)
	}
	return nil
}

// counted sleeps not at all, and stops the service after a number of sleeps.
type counted struct {
	sleeps int
	stop   context.CancelFunc
	after  int
}

func (c *counted) Sleep(time.Duration) {
	c.sleeps++
	if c.sleeps >= c.after {
		c.stop()
	}
}

func serviceOver(n *network, psk [32]byte, hold time.Duration, c *counted) *service {
	return &service{dev: n, files: noFiles{}, keys: oneKey{psk: psk}, random: fixedRandom{}, sleep: c,
		logger: log.New(io.Discard, "", 0), ssid: "Home net", hold: hold, keepAddress: true}
}

func TestTheServiceJoinsAndGivesTheLinkToTheKernel(t *testing.T) {
	n := newNetwork(t, "the right one")
	ctx, stop := context.WithCancel(context.Background())
	defer stop()
	s := serviceOver(n, n.psk, 1500*time.Millisecond, &counted{stop: stop, after: 99})
	if err := s.serve(ctx); err != nil {
		t.Fatal(err)
	}
	if n.keys != 2 || !n.open || len(n.linkUps) != 1 || n.linkDowns != 1 || n.disconnects != 1 {
		t.Fatalf("keys %d, port %v, link ups %d, downs %d, disconnects %d", n.keys, n.open, len(n.linkUps), n.linkDowns, n.disconnects)
	}
	up := n.linkUps[0]
	if len(up) != 10 || up[1] != 4 || up[2] != 1 || !bytes.Equal(up[3:9], n.station[:]) || up[9] != 1 {
		t.Fatalf("the link's word to the kernel: % x", up)
	}
}

func TestTheServiceJoinsAgainWhenTheLinkIsLost(t *testing.T) {
	n := newNetwork(t, "the right one")
	n.drops = true
	ctx, stop := context.WithCancel(context.Background())
	c := &counted{stop: stop, after: 2}
	if err := serviceOver(n, n.psk, 0, c).serve(ctx); err != nil {
		t.Fatal(err)
	}
	if len(n.linkUps) != 2 || n.linkDowns != 2 || c.sleeps != 2 {
		t.Fatalf("link ups %d, downs %d, waits %d", len(n.linkUps), n.linkDowns, c.sleeps)
	}
}

func TestTheServiceEndsOnAMissingKeyOrAnotherNetworksName(t *testing.T) {
	n := newNetwork(t, "the right one")
	s := serviceOver(n, n.psk, 0, &counted{after: 99})
	s.keys = oneKey{err: errNoKey}
	if err := s.serve(context.Background()); !errors.Is(err, errNoKey) {
		t.Fatalf("no key: %v", err)
	}
	ctx, stop := context.WithCancel(context.Background())
	c := &counted{stop: stop, after: 1}
	s = serviceOver(newNetwork(t, "the right one"), n.psk, 0, c)
	s.ssid = "Another net"
	if err := s.serve(ctx); err != nil || c.sleeps != 1 {
		t.Fatalf("a network that is not heard is waited for: %v, %d waits", err, c.sleeps)
	}
}

func TestWhatTheFirmwareSaysIsNotedOnceAndTheLinksEndKept(t *testing.T) {
	var notes int
	l := &link{note: func(string, ...any) { notes++ }}
	m := &messenger{kept: []aicboot.Reply{{ID: 0x0044}, {ID: 0x0044}, {ID: aicfmac.MsgScanResult}, {ID: aicfmac.MsgDisconnected}, {ID: 0x140b}}}
	said := map[uint16]bool{}
	l.noteWhatTheFirmwareSaid(m, said)
	if notes != 2 || len(m.kept) != 1 || m.kept[0].ID != aicfmac.MsgDisconnected {
		t.Fatalf("%d notes, kept %+v", notes, m.kept)
	}
	m.kept = append(m.kept, aicboot.Reply{ID: 0x0044})
	l.noteWhatTheFirmwareSaid(m, said)
	if notes != 2 || len(m.kept) != 1 {
		t.Fatalf("noted again: %d, kept %d", notes, len(m.kept))
	}
}

func TestChoose(t *testing.T) {
	nets := []aicfmac.Network{{SSID: "a", Security: aicfmac.Open, RSSI: -30}, {SSID: "b", Security: aicfmac.WPA2, RSSI: -50, MHz: 2412},
		{SSID: "b", Security: aicfmac.WPA2, RSSI: -58, MHz: 5180, Band: aicfmac.Band5G}, {SSID: "c", Security: aicfmac.WPA2, RSSI: -40, MHz: 2437},
		{SSID: "c", Security: aicfmac.WPA2, RSSI: -75, MHz: 5500, Band: aicfmac.Band5G}}
	if n, err := choose(nets, "b", anyBand); err != nil || n.MHz != 5180 {
		t.Fatalf("5 GHz a little weaker is still chosen: %+v %v", n, err)
	}
	if n, err := choose(nets, "c", anyBand); err != nil || n.MHz != 2437 {
		t.Fatalf("5 GHz much weaker is not: %+v %v", n, err)
	}
	if _, err := choose(nets, "a", anyBand); !errors.Is(err, errNotWPA2) {
		t.Fatalf("an open network: %v", err)
	}
	if n, err := choose(nets, "b", only2G4); err != nil || n.MHz != 2412 {
		t.Fatalf("2.4 GHz alone: %+v %v", n, err)
	}
	if n, err := choose(nets, "c", only5G); err != nil || n.MHz != 5500 {
		t.Fatalf("5 GHz alone: %+v %v", n, err)
	}
	if _, err := choose(nets[:2], "b", only5G); !errors.Is(err, errNotHeard) {
		t.Fatalf("5 GHz alone, heard on 2.4 only: %v", err)
	}
	for _, name := range []string{"d", ""} {
		if _, err := choose(nets, name, anyBand); !errors.Is(err, errNotHeard) {
			t.Fatalf("a network not heard (%q): %v", name, err)
		}
	}
}
