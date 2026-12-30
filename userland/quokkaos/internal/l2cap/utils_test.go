package l2cap

import (
	"bytes"
	"errors"
	"testing"
)

func TestEncode(t *testing.T) {
	got, err := Encode(ChannelAttribute, []byte{0x10, 1, 0})
	if err != nil || !bytes.Equal(got, []byte{3, 0, 4, 0, 0x10, 1, 0}) {
		t.Fatalf("% x, %v", got, err)
	}
	if got, err = Encode(ChannelSecurity, nil); err != nil || !bytes.Equal(got, []byte{0, 0, 6, 0}) {
		t.Errorf("empty: % x, %v", got, err)
	}
	if _, err = Encode(ChannelAttribute, make([]byte, MaxFrame)); !errors.Is(err, ErrTooLong) {
		t.Errorf("too long: %v", err)
	}
}

func TestPieces(t *testing.T) {
	frame := make([]byte, 60)
	for i := range frame {
		frame[i] = byte(i)
	}
	got := Pieces(frame, 27)
	if len(got) != 3 || len(got[0]) != 27 || len(got[1]) != 27 || len(got[2]) != 6 || got[2][0] != 54 {
		t.Fatalf("%d pieces", len(got))
	}
	if got = Pieces(frame[:27], 27); len(got) != 1 || len(got[0]) != 27 {
		t.Errorf("a frame that just fits: %d pieces", len(got))
	}
	if got = Pieces(frame, 0); len(got) != 1 || len(got[0]) != 60 {
		t.Errorf("no limit: %d pieces", len(got))
	}
}

func TestFeedPutsAFrameTogether(t *testing.T) {
	var a Assembler
	frame, _ := Encode(ChannelAttribute, bytes.Repeat([]byte{7}, 50))
	pieces := Pieces(frame, 27)
	if _, done, err := a.Feed(true, pieces[0]); done || err != nil {
		t.Fatalf("after the first piece: %v, %v", done, err)
	}
	got, done, err := a.Feed(false, pieces[1])
	if !done || err != nil || got.Channel != ChannelAttribute || len(got.Payload) != 50 || got.Payload[49] != 7 {
		t.Fatalf("%+v, %v, %v", got, done, err)
	}
	whole, _ := Encode(ChannelSecurity, []byte{1, 2})
	if got, done, err = a.Feed(true, whole); !done || err != nil || got.Channel != ChannelSecurity || !bytes.Equal(got.Payload, []byte{1, 2}) {
		t.Errorf("a frame in one piece after it: %+v, %v, %v", got, done, err)
	}
}

func TestFeedAHeaderInTwoPieces(t *testing.T) {
	var a Assembler
	if _, done, err := a.Feed(true, []byte{2, 0}); done || err != nil {
		t.Fatalf("half a header: %v, %v", done, err)
	}
	got, done, err := a.Feed(false, []byte{4, 0, 8, 9})
	if !done || err != nil || !bytes.Equal(got.Payload, []byte{8, 9}) {
		t.Errorf("%+v, %v, %v", got, done, err)
	}
}

func TestFeedWhatFitsNoFrame(t *testing.T) {
	var a Assembler
	if _, _, err := a.Feed(false, []byte{1, 2, 3}); !errors.Is(err, ErrOutOfStep) {
		t.Errorf("a piece that goes on with nothing: %v", err)
	}
	if _, _, err := a.Feed(true, []byte{2, 0, 4, 0, 1, 2, 3}); !errors.Is(err, ErrOutOfStep) {
		t.Errorf("a piece longer than its frame: %v", err)
	}
	if _, _, err := a.Feed(true, []byte{0xff, 0xff, 4, 0, 1}); !errors.Is(err, ErrTooLong) {
		t.Errorf("a frame of 65535 bytes: %v", err)
	}
	if _, _, err := a.Feed(false, []byte{1}); !errors.Is(err, ErrOutOfStep) {
		t.Errorf("going on after a frame was refused: %v", err)
	}
	if got, done, err := a.Feed(true, []byte{1, 0, 4, 0, 5}); !done || err != nil || got.Payload[0] != 5 {
		t.Errorf("the next first piece starts clean: %+v, %v, %v", got, done, err)
	}
}

// A peer that sends first pieces of a long frame for ever never makes the assembler grow.
func TestFeedIsBounded(t *testing.T) {
	var a Assembler
	piece := append([]byte{0xf0, 0x0f, 4, 0}, make([]byte, 1017)...)
	_, _, _ = a.Feed(true, piece)
	for range 100 {
		if _, _, err := a.Feed(false, make([]byte, 1021)); err != nil {
			break
		}
	}
	if cap(a.buf) > 3*MaxFrame {
		t.Errorf("the assembler grew to %d bytes", cap(a.buf))
	}
}

func BenchmarkEncode(b *testing.B) {
	payload := make([]byte, 23)
	for b.Loop() {
		_, _ = Encode(ChannelAttribute, payload)
	}
}

func BenchmarkPieces(b *testing.B) {
	frame := make([]byte, 517)
	for b.Loop() {
		_ = Pieces(frame, 27)
	}
}

func BenchmarkFeed(b *testing.B) {
	var a Assembler
	frame, _ := Encode(ChannelAttribute, make([]byte, 50))
	pieces := Pieces(frame, 27)
	for b.Loop() {
		_, _, _ = a.Feed(true, pieces[0])
		_, _, _ = a.Feed(false, pieces[1])
	}
}
