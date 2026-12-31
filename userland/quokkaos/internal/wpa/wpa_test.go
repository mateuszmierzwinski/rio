package wpa

import (
	"bytes"
	"encoding/hex"
	"errors"
	"testing"
)

func unhex(t testing.TB, s string) []byte {
	t.Helper()
	b, err := hex.DecodeString(s)
	if err != nil {
		t.Fatal(err)
	}
	return b
}

// The standard's own example (IEEE 802.11, annex J.4): "password" on the network "IEEE".
func TestPSKOfTheStandardsExample(t *testing.T) {
	psk, err := PSK("password", "IEEE")
	if err != nil || hex.EncodeToString(psk[:]) != "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e" {
		t.Fatalf("%x %v", psk, err)
	}
	for _, bad := range []string{"short", string(make([]byte, 64))} {
		if _, err := PSK(bad, "IEEE"); !errors.Is(err, ErrPassphrase) {
			t.Errorf("a passphrase of %d characters: %v", len(bad), err)
		}
	}
}

// The standard's example of the function the keys are made with (annex J.3, the first case).
func TestPRFOfTheStandardsExample(t *testing.T) {
	key := bytes.Repeat([]byte{0x0b}, 20)
	got := prf(key, "prefix", []byte("Hi There"), 64)
	want := "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a"
	if hex.EncodeToString(got) != want {
		t.Fatalf("%x", got)
	}
}

// RFC 3394, 4.1: 128 bits of key data wrapped with a 128-bit key.
func TestUnwrapOfTheRFCsExample(t *testing.T) {
	var kek Key
	copy(kek[:], unhex(t, "000102030405060708090a0b0c0d0e0f"))
	got, err := Unwrap(kek, unhex(t, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5"))
	if err != nil || hex.EncodeToString(got) != "00112233445566778899aabbccddeeff" {
		t.Fatalf("%x %v", got, err)
	}
	damaged := unhex(t, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe4")
	for name, w := range map[string][]byte{"damaged": damaged, "short": damaged[:16], "not whole blocks": damaged[:23]} {
		if _, err := Unwrap(kek, w); !errors.Is(err, ErrUnwrap) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func wrap(kek Key, plain []byte) []byte { return Wrap(kek, plain) }

func TestWrapIsWhatUnwrapUndoes(t *testing.T) {
	var kek Key
	copy(kek[:], unhex(t, "000102030405060708090a0b0c0d0e0f"))
	if got := Wrap(kek, unhex(t, "00112233445566778899aabbccddeeff")); hex.EncodeToString(got) != "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5" {
		t.Fatalf("%x", got)
	}
	if Wrap(kek, make([]byte, 12)) != nil || Wrap(kek, make([]byte, 8)) != nil {
		t.Fatal("data that is not whole blocks was wrapped")
	}
	f, _ := ParseFrame(BuildFrame(replySecond, 1, Nonce{}, nil, kek))
	if !f.ProvenBy(kek) || f.ProvenBy(Key{9}) {
		t.Fatal("ProvenBy")
	}
}

// accessPoint is the other side of the handshake, for the tests.
type accessPoint struct {
	pmk         [32]byte
	ap, station Address
	anonce      Nonce
	kck, kek    Key
	tk, gtk     Key
	replay      uint64
}

func (a *accessPoint) frame(info uint16, nonce Nonce, data []byte, signed bool) []byte {
	a.replay++
	f := BuildFrame(info, a.replay, nonce, data, a.kck)
	if !signed {
		copy(f[offMIC:], make([]byte, micBytes))
	}
	return f
}

func (a *accessPoint) first() []byte {
	return a.frame(infoSHA1AES|kindFirst, a.anonce, nil, false)
}

// groupData is the key data that carries the group key: the access
// point's RSN element, the key's entry, and padding to whole blocks.
func (a *accessPoint) groupData(index byte) []byte {
	data := append(bytes.Clone(RSNElement), elementVendor, 22, 0, 0x0f, 0xac, kdeGTK, index, 0)
	data = append(data, a.gtk[:]...)
	data = append(data, elementVendor)
	for len(data)%8 != 0 {
		data = append(data, 0)
	}
	return wrap(a.kek, data)
}

func (a *accessPoint) takeSecond(t *testing.T, second []byte) {
	t.Helper()
	f, err := ParseFrame(second)
	if err != nil || f.Info != replySecond || !bytes.Equal(f.Data, RSNElement) {
		t.Fatalf("the second message: %+v %v", f, err)
	}
	a.kck, a.kek, a.tk = PairwiseKeys(a.pmk, a.ap, a.station, a.anonce, f.Nonce)
	if !micOK(a.kck, f) {
		t.Fatal("the second message's integrity code is wrong")
	}
}

func (a *accessPoint) third() []byte {
	return a.frame(infoSHA1AES|kindThird|infoEncrypted, a.anonce, a.groupData(1), true)
}

func pair(t *testing.T) (*accessPoint, *Handshake) {
	t.Helper()
	pmk, _ := PSK("password", "IEEE")
	a := &accessPoint{pmk: pmk, ap: Address{2, 0, 0, 0, 0, 1}, station: Address{2, 0, 0, 0, 0, 9}, anonce: Nonce{7, 7}, gtk: Key{0xaa, 0xbb}, replay: 10}
	return a, NewHandshake(pmk, a.ap, a.station, Nonce{3, 1, 4})
}

func TestTheFourMessages(t *testing.T) {
	a, h := pair(t)
	second, keys, err := h.Take(a.first())
	if err != nil || keys != nil || h.Done() {
		t.Fatalf("the first message: %v %v", keys, err)
	}
	a.takeSecond(t, second)
	fourth, keys, err := h.Take(a.third())
	if err != nil || keys == nil || !h.Done() {
		t.Fatalf("the third message: %v", err)
	}
	if *keys.Pairwise != a.tk || keys.Group != a.gtk || keys.GroupIndex != 1 {
		t.Fatalf("keys %+v", keys)
	}
	f, err := ParseFrame(fourth)
	if err != nil || f.Info != replyFourth || f.Replay != a.replay || len(f.Data) != 0 || !micOK(a.kck, f) {
		t.Fatalf("the fourth message: %+v %v", f, err)
	}
}

func TestTheGroupKeyRenewed(t *testing.T) {
	a, h := pair(t)
	second, _, _ := h.Take(a.first())
	a.takeSecond(t, second)
	early := a.frame(infoSHA1AES|kindGroup|infoEncrypted, Nonce{}, a.groupData(2), true)
	if _, _, err := h.Take(early); !errors.Is(err, ErrUnexpected) {
		t.Fatalf("a group key before the four messages: %v", err)
	}
	if _, _, err := h.Take(a.third()); err != nil {
		t.Fatal(err)
	}
	a.gtk = Key{0x11, 0x22}
	reply, keys, err := h.Take(a.frame(infoSHA1AES|kindGroup|infoEncrypted, Nonce{}, a.groupData(2), true))
	if err != nil || keys.Pairwise != nil || keys.Group != a.gtk || keys.GroupIndex != 2 {
		t.Fatalf("%+v %v", keys, err)
	}
	if f, _ := ParseFrame(reply); f.Info != replyToGroup || !micOK(a.kck, f) {
		t.Fatalf("the answer: %+v", f)
	}
}

func TestAWrongPasswordIsSeenAtTheThirdMessage(t *testing.T) {
	a, h := pair(t)
	other, _ := PSK("another one", "IEEE")
	h.pmk = other
	if _, _, err := h.Take(a.first()); err != nil {
		t.Fatal(err)
	}
	a.kck, a.kek, _ = PairwiseKeys(a.pmk, a.ap, a.station, a.anonce, Nonce{3, 1, 4})
	if _, _, err := h.Take(a.third()); !errors.Is(err, ErrBadMIC) || h.Done() {
		t.Fatalf("%v, done %v", err, h.Done())
	}
}

func TestFramesThatAreRefused(t *testing.T) {
	a, h := pair(t)
	first := a.first()
	second, _, _ := h.Take(first)
	a.takeSecond(t, second)
	if _, _, err := h.Take(first); !errors.Is(err, ErrReplayed) {
		t.Fatalf("the first message again: %v", err)
	}
	third := a.third()
	plain := a.frame(infoSHA1AES|kindThird, a.anonce, RSNElement, true)
	if _, _, err := h.Take(plain); !errors.Is(err, ErrNoGroupKey) {
		t.Fatalf("a third message with no wrapped data: %v", err)
	}
	noKey := a.frame(infoSHA1AES|kindThird|infoEncrypted, a.anonce, wrap(a.kek, make([]byte, 16)), true)
	if _, _, err := h.Take(noKey); !errors.Is(err, ErrNoGroupKey) {
		t.Fatalf("key data with no group key: %v", err)
	}
	garbled := a.frame(infoSHA1AES|kindThird|infoEncrypted, a.anonce, make([]byte, 24), true)
	if _, _, err := h.Take(garbled); !errors.Is(err, ErrUnwrap) {
		t.Fatalf("key data that does not unwrap: %v", err)
	}
	if _, _, err := h.Take(a.frame(3|kindFirst, a.anonce, nil, false)); !errors.Is(err, ErrNotThisKind) {
		t.Fatalf("another key agreement: %v", err)
	}
	if _, _, err := h.Take(a.frame(infoSHA1AES|infoMIC, Nonce{}, nil, true)); !errors.Is(err, ErrUnexpected) {
		t.Fatalf("a frame of no kind: %v", err)
	}
	if _, _, err := h.Take(third[:50]); !errors.Is(err, ErrNotAKeyFrame) {
		t.Fatalf("a cut frame: %v", err)
	}
	if h.Done() {
		t.Fatal("done after nothing but refusals")
	}
	fresh := NewHandshake(a.pmk, a.ap, a.station, Nonce{})
	if _, _, err := fresh.Take(a.third()); !errors.Is(err, ErrUnexpected) {
		t.Fatalf("a third message before any first: %v", err)
	}
}

func TestParseFrameChecksItsLengths(t *testing.T) {
	good := BuildFrame(replySecond, 5, Nonce{1}, RSNElement, Key{})
	withTail := append(bytes.Clone(good), 9, 9, 9, 9)
	if f, err := ParseFrame(withTail); err != nil || !bytes.Equal(f.Data, RSNElement) || len(f.raw) != len(good) {
		t.Fatalf("a frame with bytes after it: %v", err)
	}
	for name, change := range map[string]func([]byte){
		"not a key frame":       func(b []byte) { b[1] = 0 },
		"not RSN's descriptor":  func(b []byte) { b[eapolHead] = 254 },
		"a length past the end": func(b []byte) { be.PutUint16(b[2:], 5000) },
		"data past the frame":   func(b []byte) { be.PutUint16(b[offDataLen:], 500) },
	} {
		b := bytes.Clone(good)
		change(b)
		if _, err := ParseFrame(b); !errors.Is(err, ErrNotAKeyFrame) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestGroupKeyAmongOtherEntries(t *testing.T) {
	data := []byte{0x30, 2, 1, 0, elementVendor, 6, 0, 0x0f, 0xac, 4, 1, 2, elementVendor, 22, 0, 0x0f, 0xac, kdeGTK, 2, 0}
	data = append(data, bytes.Repeat([]byte{5}, 16)...)
	key, index, err := GroupKey(data)
	if err != nil || index != 2 || key[0] != 5 {
		t.Fatalf("%x %d %v", key, index, err)
	}
	if _, _, err := GroupKey([]byte{elementVendor, 40, 1}); !errors.Is(err, ErrNoGroupKey) {
		t.Fatalf("an entry longer than the data: %v", err)
	}
}

func BenchmarkPSK(b *testing.B) {
	for b.Loop() {
		_, _ = PSK("password", "IEEE")
	}
}

func BenchmarkPairwiseKeys(b *testing.B) {
	var pmk [32]byte
	for b.Loop() {
		PairwiseKeys(pmk, Address{1}, Address{2}, Nonce{3}, Nonce{4})
	}
}

func BenchmarkBuildAndParseFrame(b *testing.B) {
	for b.Loop() {
		_, _ = ParseFrame(BuildFrame(replySecond, 5, Nonce{1}, RSNElement, Key{}))
	}
}

func BenchmarkUnwrap(b *testing.B) {
	w := wrap(Key{1}, make([]byte, 56))
	for b.Loop() {
		_, _ = Unwrap(Key{1}, w)
	}
}

func BenchmarkGroupKey(b *testing.B) {
	data := append([]byte{elementVendor, 22, 0, 0x0f, 0xac, kdeGTK, 2, 0}, make([]byte, 16)...)
	for b.Loop() {
		_, _, _ = GroupKey(data)
	}
}
