package smp

import (
	"bytes"
	"encoding/hex"
	"testing"
)

// keyOf is a 128-bit number written highest byte first, as the specification prints its samples.
func keyOf(t testing.TB, text string) Key {
	t.Helper()
	raw, err := hex.DecodeString(text)
	if err != nil || len(raw) != KeyBytes {
		t.Fatalf("%q is not 16 bytes of hex", text)
	}
	var k Key
	copy(k[:], reversed(raw))
	return k
}

func TestReversed(t *testing.T) {
	if got := reversed([]byte{1, 2, 3}); !bytes.Equal(got, []byte{3, 2, 1}) {
		t.Errorf("% x", got)
	}
	if got := reversed(nil); len(got) != 0 {
		t.Errorf("% x", got)
	}
}

// AES-128's own first sample (FIPS-197, appendix C.1), through the byte order used here.
func TestEncrypt(t *testing.T) {
	got := encrypt(keyOf(t, "000102030405060708090a0b0c0d0e0f"), keyOf(t, "00112233445566778899aabbccddeeff"))
	if got != keyOf(t, "69c4e0d86a7b0430d8cdb78070b4c55a") {
		t.Errorf("% x", reversed(got[:]))
	}
}

func TestXor(t *testing.T) {
	a, b := Key{0xff, 0x0f}, Key{0x0f, 0x0f, 1}
	if got := xor(a, b); got != (Key{0xf0, 0x00, 1}) {
		t.Errorf("% x", got)
	}
}

// The specification's sample for c1 (Vol 3 Part H, 2.2.3).
func TestConfirm(t *testing.T) {
	request := [7]byte{0x01, 0x01, 0x00, 0x00, 0x10, 0x07, 0x07}
	response := [7]byte{0x02, 0x03, 0x00, 0x00, 0x08, 0x00, 0x05}
	initiator := Party{Address: [6]byte{0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xa1}, AddressKind: 1}
	responder := Party{Address: [6]byte{0xb6, 0xb5, 0xb4, 0xb3, 0xb2, 0xb1}, AddressKind: 0}
	got := confirm(Key{}, keyOf(t, "5783d52156ad6f0e6388274ec6702ee0"), request, response, initiator, responder)
	if got != keyOf(t, "1e1e3fef878988ead2a74dc5bef13b86") {
		t.Errorf("% x", reversed(got[:]))
	}
}

// The specification's sample for s1 (2.2.4).
func TestShortTermKey(t *testing.T) {
	r1, r2 := keyOf(t, "000f0e0d0c0b0a091122334455667788"), keyOf(t, "010203040506070899aabbccddeeff00")
	got := shortTermKey(Key{}, r1, r2) // r1 is the responder's number, r2 the initiator's
	if got != keyOf(t, "9a1fe1f0e8b0f49b5b4216ae796da062") {
		t.Errorf("% x", reversed(got[:]))
	}
}

func TestPairingRequest(t *testing.T) {
	if got := PairingRequest(); got != [7]byte{0x01, 0x03, 0x00, 0x01, 16, 0x00, 0x03} {
		t.Errorf("% x", got)
	}
}

func TestSecurityRequested(t *testing.T) {
	if !SecurityRequested([]byte{0x0b, 0x01}) {
		t.Error("a security request was not seen")
	}
	for _, other := range [][]byte{nil, {0x0b}, {0x0b, 1, 2}, {0x01, 1}} {
		if SecurityRequested(other) {
			t.Errorf("% x was taken for a security request", other)
		}
	}
}

func TestFailure(t *testing.T) {
	if got := failure(ReasonConfirmFailed); !bytes.Equal(got, []byte{0x05, 0x04}) {
		t.Errorf("% x", got)
	}
}

func BenchmarkReversed(b *testing.B) {
	k := make([]byte, 16)
	for b.Loop() {
		_ = reversed(k)
	}
}

func BenchmarkEncrypt(b *testing.B) {
	var k, p Key
	for b.Loop() {
		_ = encrypt(k, p)
	}
}

func BenchmarkXor(b *testing.B) {
	var x, y Key
	for b.Loop() {
		_ = xor(x, y)
	}
}

func BenchmarkConfirm(b *testing.B) {
	var k, r Key
	for b.Loop() {
		_ = confirm(k, r, [7]byte{}, [7]byte{}, Party{}, Party{})
	}
}

func BenchmarkShortTermKey(b *testing.B) {
	var k, r Key
	for b.Loop() {
		_ = shortTermKey(k, r, r)
	}
}

func BenchmarkPairingRequest(b *testing.B) {
	for b.Loop() {
		_ = PairingRequest()
	}
}

func BenchmarkSecurityRequested(b *testing.B) {
	pdu := []byte{0x0b, 0x01}
	for b.Loop() {
		_ = SecurityRequested(pdu)
	}
}

func BenchmarkFailure(b *testing.B) {
	for b.Loop() {
		_ = failure(ReasonUnspecified)
	}
}
