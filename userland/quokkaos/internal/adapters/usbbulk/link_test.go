package usbbulk

import (
	"bytes"
	"encoding/binary"
	"errors"
	"testing"
)

// fakeNode is the kernel's node: it keeps what was written and answers as
// the kernel does, from a device that echoes what it was last sent.
type fakeNode struct {
	written [][]byte
	answer  []byte
	last    []byte
	stall   bool
}

func (f *fakeNode) Write(b []byte) (int, error) {
	f.written = append(f.written, append([]byte(nil), b...))
	result := byte(0)
	if f.stall {
		result = errnoStalled
	}
	switch b[0] {
	case requestOpen:
		f.answer = []byte{requestOpen, b[1], result}
	case requestSend:
		f.last = append([]byte(nil), b[2:]...)
		f.answer = binary.LittleEndian.AppendUint32([]byte{requestSend, b[1], result}, uint32(len(b)-2))
	case requestTake:
		f.answer = append([]byte{requestTake, b[1], result}, f.last...)
	case requestControl:
		f.answer = []byte{answerControl, b[1], result, 0xaa, 0xbb}
	}
	if result != 0 {
		f.answer = f.answer[:answerHead]
	}
	return len(b), nil
}

func (f *fakeNode) Read(b []byte) (int, error) {
	return copy(b, f.answer), nil
}

var phone = Interface{Device: 5, Vendor: 0x18d1, Product: 0x4ee1, Class: 6, Subclass: 1, Protocol: 1, Configuration: 1,
	Out: 0x01, In: 0x81, PacketOut: 512, PacketIn: 512}

func TestTheListIsRead(t *testing.T) {
	text := "held: no\ncontrols: 0\nsent_bytes: 0\ntaken_bytes: 0\nfailed: 0\n" +
		"device 5 18d1:4ee1 interface 0 class 06 01 01 configuration 1 out 01 512 in 81 512\n" +
		"device 5 18d1:4ee1 interface 1 class ff 42 01 configuration 1 out 02 1024 in 82 1024\n" +
		"device 9 05ac:12a8 interface\n"
	all := ParseInterfaces(text)
	if len(all) != 2 || all[0] != phone || all[1].Subclass != 0x42 || all[1].PacketIn != 1024 || all[1].In != 0x82 {
		t.Fatalf("read: %+v", all)
	}
	if got := Matching(all, 0xff, 0x42, -1); len(got) != 1 || got[0].Number != 1 {
		t.Fatalf("the debugger's: %+v", got)
	}
	if got := Matching(all, 8, -1, -1); len(got) != 0 {
		t.Fatalf("a disk's: %+v", got)
	}
	if got := ParseInterfaces(""); got != nil {
		t.Fatalf("nothing: %+v", got)
	}
}

func TestALinkSendsAndTakes(t *testing.T) {
	node := &fakeNode{}
	l, err := Open(node, phone)
	if err != nil {
		t.Fatal(err)
	}
	if want := []byte{4, 5, 1, 0x01, 0x81, 0x00, 0x02, 0x00, 0x02}; !bytes.Equal(node.written[0], want) {
		t.Fatalf("the open request: %x", node.written[0])
	}
	if err := l.Send([]byte("hello")); err != nil {
		t.Fatal(err)
	}
	got, err := l.Take(TransferMax)
	if err != nil || string(got) != "hello" {
		t.Fatalf("taken %q, %v", got, err)
	}
	if want := []byte{6, 5, 0x00, 0x80, 0x00, 0x00}; !bytes.Equal(node.written[2], want) {
		t.Fatalf("the take request: %x", node.written[2])
	}
	data, err := l.Control(0x80, 6, 0x0100, 0, 2, nil)
	if err != nil || !bytes.Equal(data, []byte{0xaa, 0xbb}) {
		t.Fatalf("control: %x, %v", data, err)
	}
	if want := []byte{1, 5, 0x80, 6, 0x00, 0x01, 0, 0, 2, 0}; !bytes.Equal(node.written[3], want) {
		t.Fatalf("the control request: %x", node.written[3])
	}
}

func TestWhatIsRefused(t *testing.T) {
	node := &fakeNode{}
	l, _ := Open(node, phone)
	if err := l.Send(nil); !errors.Is(err, ErrTooLong) {
		t.Fatalf("nothing sent: %v", err)
	}
	if err := l.Send(make([]byte, TransferMax+1)); !errors.Is(err, ErrTooLong) {
		t.Fatalf("too much sent: %v", err)
	}
	if _, err := l.Take(TransferMax + 1); !errors.Is(err, ErrTooLong) {
		t.Fatalf("too much asked: %v", err)
	}
	if _, err := l.Control(0x40, 1, 0, 0, 3, []byte{1}); !errors.Is(err, ErrTooLong) {
		t.Fatalf("data that is not the length said: %v", err)
	}
	node.stall = true
	var refused *TransferError
	if err := l.Send([]byte("x")); !errors.As(err, &refused) || !refused.Stalled() {
		t.Fatalf("a stall: %v", err)
	}
	if _, err := Open(node, phone); !errors.As(err, &refused) {
		t.Fatalf("an open refused: %v", err)
	}
	node.stall = false
	if err := l.ClearHalts(); err != nil || len(node.written) < 2 {
		t.Fatalf("clearing: %v", err)
	}
	last := node.written[len(node.written)-1]
	if want := []byte{1, 5, 0x02, 1, 0, 0, 0x81, 0, 0, 0}; !bytes.Equal(last, want) {
		t.Fatalf("the clear request: %x", last)
	}
}

func TestAnswersThatDoNotFit(t *testing.T) {
	for name, b := range map[string][]byte{"too short": {6, 5}, "another kind": {5, 5, 0}, "another device": {6, 4, 0}} {
		if _, err := decodeAnswer(b, requestTake, 5); !errors.Is(err, ErrAnswer) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func BenchmarkParseInterfaces(b *testing.B) {
	text := "device 5 18d1:4ee1 interface 0 class 06 01 01 configuration 1 out 01 512 in 81 512\n"
	for b.Loop() {
		_ = ParseInterfaces(text)
	}
}

func BenchmarkMatching(b *testing.B) {
	all := []Interface{phone, phone, phone}
	for b.Loop() {
		_ = Matching(all, 6, 1, 1)
	}
}

func BenchmarkEncodeOpen(b *testing.B) {
	for b.Loop() {
		_ = encodeOpen(phone)
	}
}

func BenchmarkEncodeSend(b *testing.B) {
	data := make([]byte, 512)
	for b.Loop() {
		_ = encodeSend(5, data)
	}
}

func BenchmarkEncodeTake(b *testing.B) {
	for b.Loop() {
		_ = encodeTake(5, TransferMax)
	}
}

func BenchmarkEncodeControl(b *testing.B) {
	for b.Loop() {
		_ = encodeControl(5, 0x80, 6, 0x100, 0, 18, nil)
	}
}

func BenchmarkDecodeAnswer(b *testing.B) {
	raw := []byte{6, 5, 0, 1, 2, 3}
	for b.Loop() {
		_, _ = decodeAnswer(raw, requestTake, 5)
	}
}
