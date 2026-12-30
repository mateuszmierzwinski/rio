package main

import (
	"bytes"
	"context"
	"crypto/aes"
	"errors"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// backwards is b with its bytes in the opposite order.
func backwards(b []byte) []byte {
	out := make([]byte, len(b))
	for i, v := range b {
		out[len(b)-1-i] = v
	}
	return out
}

// testConfirm is the security manager's confirm value (c1 with an all-zero
// key), written here a second time from the specification so the test does
// not lean on the code under test: e(e(r xor p1) xor p2), every number
// lowest byte first on the air and highest first inside AES.
func testConfirm(random [16]byte, request, response []byte, initiator, responder smp.Party) []byte {
	block, _ := aes.NewCipher(make([]byte, 16))
	p1 := append([]byte{initiator.AddressKind, responder.AddressKind}, append(bytes.Clone(request), response...)...)
	p2 := append(append(bytes.Clone(responder.Address[:]), initiator.Address[:]...), 0, 0, 0, 0)
	x := make([]byte, 16)
	for i := range x {
		x[i] = random[i] ^ p1[i]
	}
	block.Encrypt(x, backwards(x))
	x = backwards(x)
	for i := range x {
		x[i] ^= p2[i]
	}
	block.Encrypt(x, backwards(x))
	return backwards(x)
}

// securityFromPeer is one security unit as the controller hands it up.
func securityFromPeer(unit []byte) []byte {
	frame, _ := l2cap.Encode(l2cap.ChannelSecurity, unit)
	return append([]byte{hci.KindData, byte(peerHandle), 0x20, byte(len(frame)), 0}, frame...)
}

var (
	ourParty    = smp.Party{Address: [6]byte{9, 9, 9, 9, 9, 9}}
	theirParty  = smp.Party{Address: [6]byte{6, 5, 4, 3, 2, 1}} // as fakePeer's connection says
	ourRandom   = smp.Key{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}
	mouseRandom = [16]byte{16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1}
)

// pairingPeer is a mouse at the other end: it answers the pairing units,
// reports encryption when the controller is told to start it, and then
// sends its keys.
type pairingPeer struct {
	fakePeer
	request   []byte
	response  []byte
	lies      bool // its confirm is not its random number's
	hangsUp   bool // it disconnects instead of answering the request
	encrypted int  // times the controller was asked to encrypt
	stk       []byte
}

func (p *pairingPeer) commands(op hci.Opcode, parameters []byte) [][]byte {
	if op != hci.OpLEStartEncryption {
		return p.fakePeer.commands(op, parameters)
	}
	p.encrypted++
	p.stk = bytes.Clone(parameters[12:])
	changed := []byte{hci.KindEvent, hci.EventEncryptionChange, 4, 0, byte(peerHandle), 0, 1}
	return [][]byte{status(op, 0), changed,
		securityFromPeer(append([]byte{smp.OpLongTermKey}, bytes.Repeat([]byte{0xaa}, 16)...)),
		securityFromPeer([]byte{smp.OpKeyIdentity, 0x34, 0x12, 1, 2, 3, 4, 5, 6, 7, 8})}
}

func (p *pairingPeer) data(packet []byte) [][]byte {
	unit := packet[5+l2cap.HeaderBytes:]
	switch unit[0] {
	case smp.OpPairingRequest:
		if p.hangsUp {
			return [][]byte{{hci.KindEvent, hci.EventDisconnectionComplete, 4, 0, byte(peerHandle), 0, 0x13}}
		}
		p.request = bytes.Clone(unit)
		p.response = []byte{smp.OpPairingResponse, 3, 0, 1, 16, 0, 1} // no screen, bonding, a full key, its long-term key only
		return [][]byte{securityFromPeer(p.response)}
	case smp.OpConfirm:
		random := mouseRandom
		if p.lies {
			random[0] ^= 1
		}
		return [][]byte{securityFromPeer(append([]byte{smp.OpConfirm}, testConfirm(random, p.request, p.response, ourParty, theirParty)...))}
	case smp.OpRandom:
		return [][]byte{securityFromPeer(append([]byte{smp.OpRandom}, mouseRandom[:]...))}
	}
	return nil
}

// linkedTo is a link to this peer.
func linkedTo(t *testing.T, p *pairingPeer) (*link, *fakeController) {
	t.Helper()
	fake := &fakeController{answer: p.commands, data: p.data}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	l, err := c.connect(context.Background(), hci.Address{6, 5, 4, 3, 2, 1}, 0)
	if err != nil {
		t.Fatal(err)
	}
	return l, fake
}

func TestPairingToABond(t *testing.T) {
	p := &pairingPeer{}
	l, fake := linkedTo(t, p)
	bond, err := l.pair(context.Background(), ourParty, ourRandom)
	if err != nil {
		t.Fatal(err)
	}
	if !bond.HasLongTermKey || bond.EDIV != 0x1234 || bond.LongTermKey[0] != 0xaa || bond.Rand != [8]byte{1, 2, 3, 4, 5, 6, 7, 8} || bond.KeySize != 16 {
		t.Errorf("%+v", bond)
	}
	if p.encrypted != 1 || len(p.stk) != 16 || bytes.Equal(p.stk, make([]byte, 16)) {
		t.Errorf("the link was asked to be encrypted %d time(s) with % x", p.encrypted, p.stk)
	}
	var confirmSent []byte
	for _, packet := range fake.sent {
		if packet[0] == hci.KindData && packet[5+l2cap.HeaderBytes] == smp.OpConfirm {
			confirmSent = packet[5+l2cap.HeaderBytes+1:]
		}
	}
	if !bytes.Equal(confirmSent, testConfirm(ourRandom, p.request, p.response, ourParty, theirParty)) {
		t.Errorf("this side's confirm is not what the specification's sum gives: % x", confirmSent)
	}
}

func TestPairingWithADeviceThatLies(t *testing.T) {
	p := &pairingPeer{lies: true}
	l, fake := linkedTo(t, p)
	if _, err := l.pair(context.Background(), ourParty, ourRandom); !errors.Is(err, smp.ErrConfirm) {
		t.Fatalf("%v", err)
	}
	if p.encrypted != 0 {
		t.Error("the link was encrypted with a key from a pairing that failed")
	}
	last := fake.sent[len(fake.sent)-1]
	if !bytes.Equal(last[5+l2cap.HeaderBytes:], []byte{smp.OpFailed, smp.ReasonConfirmFailed}) {
		t.Errorf("the device was not told: % x", last)
	}
}

func TestPairingWhenTheDeviceGoesAway(t *testing.T) {
	l, _ := linkedTo(t, &pairingPeer{hangsUp: true})
	if _, err := l.pair(context.Background(), ourParty, ourRandom); !errors.Is(err, errDisconnected) {
		t.Errorf("%v", err)
	}
}

func TestPairingWhenEncryptionIsRefused(t *testing.T) {
	p := &pairingPeer{}
	l, fake := linkedTo(t, p)
	fake.answer = func(op hci.Opcode, parameters []byte) [][]byte {
		if op == hci.OpLEStartEncryption {
			return [][]byte{status(op, 0), {hci.KindEvent, hci.EventEncryptionChange, 4, 0x06, byte(peerHandle), 0, 0}}
		}
		return p.commands(op, parameters)
	}
	if _, err := l.pair(context.Background(), ourParty, ourRandom); !errors.Is(err, errNotEncrypted) {
		t.Errorf("%v", err)
	}
}
