package main

import (
	"bytes"
	"context"
	"errors"
	"io"
	"log"
	"net"
	"net/netip"
	"testing"
	"time"
)

// aQuery is a name query for an address of "rio.example".
func aQuery(kind uint16) []byte {
	q := []byte{0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0}
	q = append(q, 3, 'r', 'i', 'o', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0)
	return append(q, byte(kind>>8), byte(kind), 0, 1)
}

// fixedResolver answers every query with the same bytes.
type fixedResolver struct {
	answer []byte
	asked  int
	broken bool
}

func (f *fixedResolver) Resolve([]byte) ([]byte, error) {
	f.asked++
	if f.broken {
		return nil, errors.New("the network's name service does not answer")
	}
	return f.answer, nil
}

func TestAGuestNotYetThroughGetsTheWelcomePagesAddressForEveryName(t *testing.T) {
	g := openGate()
	up := &fixedResolver{answer: []byte("real")}
	n := newNames(g, up, log.New(io.Discard, "", 0))
	answer := n.answerFor(aQuery(1), netip.MustParseAddr(guest))
	if len(answer) < 16 || answer[2]&0x80 == 0 || answer[7] != 1 || !bytes.HasSuffix(answer, []byte{0, 0, 0, 0, 0, 4, 10, 42, 3, 1}) || up.asked != 0 {
		t.Fatalf("% x", answer)
	}
	if !bytes.Equal(answer[:2], []byte{0x12, 0x34}) || answer[3]&0x0f != 0 {
		t.Fatal("not the query's number, or an error code")
	}
	six := n.answerFor(aQuery(28), netip.MustParseAddr(guest)) // an IPv6 address: nothing to give
	if len(six) != len(aQuery(28)) || six[7] != 0 || six[2]&0x80 == 0 {
		t.Fatalf("% x", six)
	}
}

func TestAGuestWhoIsThroughGetsTheNetworksOwnAnswers(t *testing.T) {
	g := openGate()
	_ = g.Admit(netip.MustParseAddr(guest))
	up := &fixedResolver{answer: []byte("the real answer")}
	n := newNames(g, up, log.New(io.Discard, "", 0))
	if answer := n.answerFor(aQuery(1), netip.MustParseAddr(guest)); string(answer) != "the real answer" || up.asked != 1 {
		t.Fatalf("%q", answer)
	}
	up.broken = true
	if answer := n.answerFor(aQuery(1), netip.MustParseAddr(guest)); answer != nil {
		t.Fatal("an answer was made up when the network's name service gave none")
	}
}

func TestNobodyButAGuestIsAnsweredByTheNameService(t *testing.T) {
	g := openGate()
	n := newNames(g, &fixedResolver{}, log.New(io.Discard, "", 0))
	for _, from := range []string{stranger, "10.42.4.1", "8.8.8.8", "::1"} {
		if n.answerFor(aQuery(1), netip.MustParseAddr(from)) != nil {
			t.Errorf("%s was answered", from)
		}
	}
	if newNames(&fakeGate{}, &fixedResolver{}, log.New(io.Discard, "", 0)).answerFor(aQuery(1), netip.MustParseAddr(guest)) != nil {
		t.Fatal("answered with the gate off")
	}
	if n.answerFor([]byte{1, 2, 3}, netip.MustParseAddr(guest)) != nil {
		t.Fatal("what is no query was answered")
	}
}

func TestTheNameServiceAnswersOnItsSocketUntilToldToStop(t *testing.T) {
	socket, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Skip("no UDP socket here")
	}
	g := &fakeGate{state: gateState{on: true, address: netip.MustParseAddr("127.0.0.1")}} // this test's own address is a guest's
	ctx, stop := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() {
		newNames(g, &fixedResolver{}, log.New(io.Discard, "", 0)).serve(ctx, socket)
		close(done)
	}()
	client, _ := net.Dial("udp", socket.LocalAddr().String())
	defer func() { _ = client.Close() }()
	_, _ = client.Write(aQuery(1))
	_ = client.SetReadDeadline(time.Now().Add(3 * time.Second))
	answer := make([]byte, 600)
	size, err := client.Read(answer)
	if err != nil || !bytes.HasSuffix(answer[:size], []byte{127, 0, 0, 1}) {
		t.Fatalf("%v % x", err, answer[:size])
	}
	_, _ = client.Write(make([]byte, 600)) // longer than a query may be: dropped, and the service goes on
	_, _ = client.Write(aQuery(1))
	if size, err = client.Read(answer); err != nil || size == 0 {
		t.Fatalf("the service stopped answering after a long packet: %v", err)
	}
	stop()
	select {
	case <-done:
	case <-time.After(3 * time.Second):
		t.Fatal("the service did not stop")
	}
}
