package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap"
)

const peerHandle = 0x0040

// fromPeer is one attribute unit as the controller hands it up: a frame on the attribute channel in one data packet.
func fromPeer(pdu []byte) []byte {
	frame, _ := l2cap.Encode(l2cap.ChannelAttribute, pdu)
	packet := []byte{hci.KindData, byte(peerHandle), 0x20, byte(len(frame)), 0}
	return append(packet, frame...)
}

// status is a Command Status event for `op`.
func status(op hci.Opcode, code byte) []byte {
	return []byte{hci.KindEvent, hci.EventCommandStatus, 4, code, 1, byte(op), byte(op >> 8)}
}

// fakePeer is another device behind the fake controller: it is connected to,
// lists `rounds` of services and then says there are no more, and before
// its first answer asks something of its own.
type fakePeer struct {
	rounds   [][]byte // each a Read By Group Type answer
	asked    int
	answered [][]byte // what this side said to the peer's own requests
	absent   bool     // never heard: no connection is made
	endless  bool     // answers every search with the same service
}

func (p *fakePeer) commands(op hci.Opcode, _ []byte) [][]byte {
	connected := []byte{hci.KindEvent, hci.EventLEMeta, 19, hci.SubeventConnectionComplete, 0, byte(peerHandle), 0, 0, 0,
		6, 5, 4, 3, 2, 1, 40, 0, 0, 0, 200, 0, 1}
	switch op {
	case hci.OpLEReadBufferSize:
		return [][]byte{complete(op, 0, 27, 0, 8)}
	case hci.OpLECreateConnection:
		if p.absent {
			return [][]byte{status(op, 0)}
		}
		return [][]byte{status(op, 0), connected}
	case hci.OpDisconnect:
		return [][]byte{status(op, 0), {hci.KindEvent, hci.EventDisconnectionComplete, 4, 0, byte(peerHandle), 0, 0x16}} // 0x16: ended by this host
	}
	return [][]byte{complete(op, 0)}
}

func (p *fakePeer) data(packet []byte) [][]byte {
	pdu := packet[5+l2cap.HeaderBytes:]
	switch pdu[0] {
	case att.OpReadByGroupRequest:
		return p.services(binary.LittleEndian.Uint16(pdu[1:]))
	case att.OpReadByTypeRequest:
		return [][]byte{fromPeer([]byte{att.OpReadByTypeResponse, 5, 3, 0, 'R', 'I', 'O'})}
	}
	p.answered = append(p.answered, bytes.Clone(pdu))
	return nil
}

func (p *fakePeer) services(start uint16) [][]byte {
	if p.endless {
		return [][]byte{fromPeer([]byte{att.OpReadByGroupResponse, 6, byte(start), byte(start >> 8), byte(start), byte(start >> 8), 0x00, 0x18})}
	}
	p.asked++
	if p.asked > len(p.rounds) {
		return [][]byte{fromPeer([]byte{att.OpError, att.OpReadByGroupRequest, byte(start), byte(start >> 8), att.CodeAttributeNotFound})}
	}
	answer := fromPeer(p.rounds[p.asked-1])
	if p.asked == 1 {
		return [][]byte{fromPeer(att.ExchangeMTURequest(517)), fromPeer(att.PrimaryServicesRequest(1)), answer}
	}
	return [][]byte{answer}
}

// linked is a controller connected to `p`, with short waits.
func linked(t *testing.T, p *fakePeer) (*link, *fakeController) {
	t.Helper()
	fake := &fakeController{answer: p.commands, data: p.data}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	c.wait = 100 * time.Millisecond
	l, err := c.connect(context.Background(), hci.Address{6, 5, 4, 3, 2, 1}, 0)
	if err != nil {
		t.Fatal(err)
	}
	return l, fake
}

func TestConnect(t *testing.T) {
	l, fake := linked(t, &fakePeer{})
	if l.conn.Handle != peerHandle || l.room != (hci.BufferSize{PacketBytes: 27, Packets: 8}) || l.conn.Interval != 40 {
		t.Errorf("%+v, %+v", l.conn, l.room)
	}
	create := fake.sent[1]
	if !bytes.Equal(create[10:16], []byte{6, 5, 4, 3, 2, 1}) || create[9] != 0 {
		t.Errorf("the address asked for: % x", create)
	}
}

func TestServicesAreListedAcrossAnswers(t *testing.T) {
	p := &fakePeer{rounds: [][]byte{
		{att.OpReadByGroupResponse, 6, 1, 0, 7, 0, 0x00, 0x18, 8, 0, 0x0b, 0, 0x01, 0x18},
		{att.OpReadByGroupResponse, 6, 0x0c, 0, 0x20, 0, 0x12, 0x18},
	}}
	l, _ := linked(t, p)
	found, err := l.services(context.Background())
	if err != nil || len(found) != 3 || found[2].Name.String() != "1812" || found[2].End != 0x20 || p.asked != 3 {
		t.Fatalf("%+v, %v, asked %d time(s)", found, err, p.asked)
	}
	if len(p.answered) != 2 || !bytes.Equal(p.answered[0], []byte{att.OpExchangeMTUResponse, 23, 0}) ||
		!bytes.Equal(p.answered[1], []byte{att.OpError, att.OpReadByGroupRequest, 0, 0, att.CodeNotSupported}) {
		t.Errorf("what the peer's own requests were answered with: % x", p.answered)
	}
	if name := l.name(context.Background()); name != "RIO" {
		t.Errorf("its name: %q", name)
	}
}

func TestServicesUpToTheLastHandle(t *testing.T) {
	p := &fakePeer{rounds: [][]byte{{att.OpReadByGroupResponse, 6, 1, 0, 0xff, 0xff, 0x00, 0x18}}}
	l, _ := linked(t, p)
	if found, err := l.services(context.Background()); err != nil || len(found) != 1 || p.asked != 1 {
		t.Errorf("%+v, %v, asked %d time(s)", found, err, p.asked)
	}
}

func TestServicesFromADeviceThatLies(t *testing.T) {
	back := &fakePeer{rounds: [][]byte{
		{att.OpReadByGroupResponse, 6, 0x10, 0, 0x20, 0, 0x00, 0x18},
		{att.OpReadByGroupResponse, 6, 1, 0, 5, 0, 0x00, 0x18}, // behind where the search stands
	}}
	l, _ := linked(t, back)
	if found, err := l.services(context.Background()); !errors.Is(err, att.ErrMalformed) || len(found) != 1 {
		t.Errorf("an answer behind the search: %+v, %v", found, err)
	}
	l, _ = linked(t, &fakePeer{endless: true})
	found, err := l.services(context.Background())
	if !errors.Is(err, errEndlessList) || len(found) != mostServiceAsks {
		t.Errorf("a list without end: %d service(s), %v", len(found), err)
	}
	l, _ = linked(t, &fakePeer{rounds: [][]byte{{att.OpReadByGroupResponse, 7, 1, 0, 5, 0, 1, 2, 3}}})
	if _, err = l.services(context.Background()); !errors.Is(err, att.ErrMalformed) {
		t.Errorf("a name of three bytes: %v", err)
	}
}

func TestConnectToADeviceThatIsNotThere(t *testing.T) {
	p := &fakePeer{absent: true}
	fake := &fakeController{answer: p.commands}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Millisecond)
	defer cancel()
	if _, err := c.connect(ctx, hci.Address{1}, 0); !errors.Is(err, errNoAnswer) {
		t.Fatalf("%v", err)
	}
	if ops := fake.sentOps(); ops[len(ops)-1] != hci.OpLECancelConnection {
		t.Errorf("the attempt was not called off: %04x", ops)
	}
}

func TestConnectionRefusedByTheController(t *testing.T) {
	failed := func(op hci.Opcode, _ []byte) [][]byte {
		if op == hci.OpLECreateConnection {
			return [][]byte{status(op, 0), {hci.KindEvent, hci.EventLEMeta, 19, hci.SubeventConnectionComplete, 0x3e, 0, 0, 0, 0,
				6, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0}}
		}
		return [][]byte{complete(op, 0, 27, 0, 8)}
	}
	var not notConnectedError
	_, err := newController(&fakeController{answer: failed}, fakeFirmware{}, &quietLog{}).connect(context.Background(), hci.Address{1}, 0)
	if !errors.As(err, &not) || not.status != 0x3e {
		t.Errorf("%v", err)
	}
}

func TestRequestWhenTheLinkEnds(t *testing.T) {
	l, fake := linked(t, &fakePeer{})
	fake.data = func([]byte) [][]byte {
		return [][]byte{{hci.KindEvent, hci.EventDisconnectionComplete, 4, 0, byte(peerHandle), 0, 0x08}}
	}
	if _, err := l.services(context.Background()); !errors.Is(err, errDisconnected) {
		t.Errorf("%v", err)
	}
}

func TestRequestThatIsNeverAnswered(t *testing.T) {
	l, fake := linked(t, &fakePeer{})
	other := []byte{hci.KindData, 0x41, 0x20, 5, 0, 1, 0, 4, 0, att.OpReadByGroupResponse} // another connection's
	fake.data = func([]byte) [][]byte { return [][]byte{other, {hci.KindData, 9}} }
	if _, err := l.services(context.Background()); !errors.Is(err, errNoAnswer) {
		t.Errorf("%v", err)
	}
}

func TestSendCutsAFrameToTheControllersPackets(t *testing.T) {
	l, fake := linked(t, &fakePeer{})
	before := len(fake.sent)
	if err := l.send(l2cap.ChannelAttribute, make([]byte, 60)); err != nil {
		t.Fatal(err)
	}
	sent := fake.sent[before:]
	if len(sent) != 3 || sent[0][2]&0x30 != 0x00 || sent[1][2]&0x30 != 0x10 || len(sent[0]) != 5+27 || len(sent[2]) != 5+10 {
		t.Errorf("%d packets: % x ...", len(sent), sent[0][:6])
	}
	if err := l.send(l2cap.ChannelAttribute, make([]byte, 27*8)); !errors.Is(err, errTooManyPieces) {
		t.Errorf("more pieces than the controller holds: %v", err)
	}
}

func TestClose(t *testing.T) {
	l, fake := linked(t, &fakePeer{})
	if err := l.close(context.Background()); err != nil {
		t.Fatal(err)
	}
	last := fake.sent[len(fake.sent)-1]
	if !bytes.Equal(last[4:], []byte{byte(peerHandle), 0, hci.ReasonUserEnded}) {
		t.Errorf("% x", last)
	}
}

// linesLog keeps what was said.
type linesLog struct{ lines []string }

func (l *linesLog) Printf(format string, args ...any) {
	l.lines = append(l.lines, fmt.Sprintf(format, args...))
}

func TestListServicesSaysWhatItFound(t *testing.T) {
	p := &fakePeer{rounds: [][]byte{{att.OpReadByGroupResponse, 6, 1, 0, 7, 0, 0x00, 0x18}}}
	fake := &fakeController{answer: p.commands, data: p.data}
	c := newController(fake, fakeFirmware{}, &quietLog{})
	c.wait = 100 * time.Millisecond
	log := &linesLog{}
	if err := listServices(context.Background(), c, log, task{connect: true, peer: hci.Address{6, 5, 4, 3, 2, 1}}); err != nil {
		t.Fatal(err)
	}
	if len(log.lines) != 3 || log.lines[1] != "service 1800, handles 0001 to 0007" || log.lines[2] != `1 service(s); it calls itself "RIO"` {
		t.Errorf("%q", log.lines)
	}
	if ops := fake.sentOps(); ops[len(ops)-1] != hci.OpDisconnect {
		t.Errorf("the connection was not ended: %04x", ops)
	}
}

func TestListServicesOfADeviceThatIsNotThere(t *testing.T) {
	p := &fakePeer{absent: true}
	c := newController(&fakeController{answer: p.commands}, fakeFirmware{}, &quietLog{})
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Millisecond)
	defer cancel()
	log := &linesLog{}
	if err := listServices(ctx, c, log, task{connect: true}); !errors.Is(err, errNoAnswer) || len(log.lines) != 0 {
		t.Errorf("%v, %q", err, log.lines)
	}
}

func TestListenOnceSaysWhatItHeard(t *testing.T) {
	quiet := func(op hci.Opcode, _ []byte) [][]byte {
		if op == hci.OpInquiry {
			return [][]byte{status(op, 0)}
		}
		return [][]byte{complete(op, 0)}
	}
	c := newController(&fakeController{answer: quiet}, fakeFirmware{}, &quietLog{})
	log := &linesLog{}
	if err := listenOnce(context.Background(), c, log, 20*time.Millisecond); err != nil {
		t.Fatal(err)
	}
	if len(log.lines) != 1 || log.lines[0] != "heard in 20ms: 0 low-energy advertisement(s) from 0 device(s), 0 classic device(s)" {
		t.Errorf("%q", log.lines)
	}
}
