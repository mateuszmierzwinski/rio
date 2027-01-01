package wpa

import (
	"errors"
	"testing"
)

// The access point's side against the station's side of this same package:
// each was written from the standard by itself, so that they agree says both read it alike.
func both(t *testing.T, stationsPassword string) (*Authenticator, *Handshake) {
	t.Helper()
	pmk, _ := PSK("password", "RIO")
	theirs, _ := PSK(stationsPassword, "RIO")
	ap, station := Address{2, 0, 0, 0, 0, 1}, Address{2, 0, 0, 0, 0, 9}
	return NewAuthenticator(pmk, ap, station, Nonce{9, 9, 9}, Key{0x11, 0x22, 0x33}, 1), NewHandshake(theirs, ap, station, Nonce{4, 2})
}

func TestTheAccessPointsSideAgreesKeysWithTheStationsSide(t *testing.T) {
	a, h := both(t, "password")
	first := a.First()
	if f, err := ParseFrame(first); err != nil || f.Info != sendFirst || f.Replay != 1 || first[offKeyLength+1] != 16 || f.MIC != [16]byte{} {
		t.Fatalf("the first message: %+v %v", f, err)
	}
	second, _, err := h.Take(first)
	if err != nil {
		t.Fatal(err)
	}
	third, err := a.Take(second)
	if err != nil || third == nil || a.Done() {
		t.Fatalf("the second message: %v", err)
	}
	fourth, keys, err := h.Take(third)
	if err != nil || keys == nil {
		t.Fatalf("the station refused the third message: %v", err)
	}
	if reply, err := a.Take(fourth); err != nil || reply != nil || !a.Done() {
		t.Fatalf("the fourth message: %v", err)
	}
	if *keys.Pairwise != a.PairwiseKey() || keys.Group != (Key{0x11, 0x22, 0x33}) || keys.GroupIndex != 1 {
		t.Fatalf("the two sides hold different keys: %+v", keys)
	}
	if a.First() != nil {
		t.Fatal("a finished handshake began again")
	}
}

func TestAWrongPasswordIsSeenAtTheSecondMessage(t *testing.T) {
	a, h := both(t, "passw0rd")
	second, _, _ := h.Take(a.First())
	if _, err := a.Take(second); !errors.Is(err, ErrBadMIC) {
		t.Fatalf("a wrong password: %v", err)
	}
	if a.Done() || a.PairwiseKey() != (Key{}) {
		t.Fatal("a refused frame left keys")
	}
}

func TestTheFirstMessageAgainHasTheNextCounterAndOnlyItsAnswerIsTaken(t *testing.T) {
	a, h := both(t, "password")
	old, _, _ := h.Take(a.First())
	again := a.First() // the station did not seem to answer
	if f, _ := ParseFrame(again); f.Replay != 2 {
		t.Fatalf("counter %d", f.Replay)
	}
	if _, err := a.Take(old); !errors.Is(err, ErrReplayed) {
		t.Fatalf("an answer to the old first message: %v", err)
	}
	second, _, _ := h.Take(again)
	if _, err := a.Take(second); err != nil {
		t.Fatal(err)
	}
}

func TestFramesTheAccessPointHasNoUseFor(t *testing.T) {
	a, h := both(t, "password")
	second, _, _ := h.Take(a.First())
	third, _ := a.Take(second)
	if _, err := a.Take(second); !errors.Is(err, ErrReplayed) {
		t.Fatalf("the second message twice: %v", err)
	}
	fourth, _, _ := h.Take(third)
	forged := append([]byte{}, fourth...)
	forged[len(forged)-20] ^= 1 // a bit of its integrity code
	if _, err := a.Take(forged); !errors.Is(err, ErrBadMIC) || a.Done() {
		t.Fatalf("a forged fourth message: %v", err)
	}
	if _, err := a.Take(third); !errors.Is(err, ErrUnexpected) {
		t.Fatalf("its own third message back: %v", err)
	}
	if _, err := a.Take([]byte{1, 2, 3}); !errors.Is(err, ErrNotAKeyFrame) {
		t.Fatalf("what is no frame: %v", err)
	}
	wrongKind := BuildFrame(1|infoPairwise|infoMIC, 2, Nonce{}, nil, Key{})
	if _, err := a.Take(wrongKind); !errors.Is(err, ErrNotThisKind) {
		t.Fatalf("a frame of the old cipher: %v", err)
	}
	if _, err := a.Take(fourth); err != nil || !a.Done() {
		t.Fatalf("the true fourth message after the forged one: %v", err)
	}
}

func TestTheThirdMessagesKeyDataIsWholeBlocks(t *testing.T) {
	a, _ := both(t, "password")
	data := a.groupKeyData()
	if len(data)%8 != 0 || len(data) != 48 || data[46] != kdePadding || data[47] != 0 {
		t.Fatalf("%d bytes: % x", len(data), data)
	}
	if key, index, err := GroupKey(data[len(RSNElement):]); err != nil || key != a.group || index != 1 {
		t.Fatalf("the group key is not found in it: %v", err)
	}
}

func BenchmarkAuthenticatorSecond(b *testing.B) {
	pmk, _ := PSK("password", "RIO")
	ap, station := Address{2, 0, 0, 0, 0, 1}, Address{2, 0, 0, 0, 0, 9}
	for b.Loop() {
		a := NewAuthenticator(pmk, ap, station, Nonce{9}, Key{1}, 1)
		h := NewHandshake(pmk, ap, station, Nonce{4})
		second, _, _ := h.Take(a.First())
		_, _ = a.Take(second)
	}
}
