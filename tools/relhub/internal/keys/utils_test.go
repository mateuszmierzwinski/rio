// SPDX-License-Identifier: MIT

package keys

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/base64"
	"errors"
	"strings"
	"testing"
)

func pair() (ed25519.PublicKey, ed25519.PrivateKey) {
	private := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{3}, ed25519.SeedSize))
	return private.Public().(ed25519.PublicKey), private
}

func TestID(t *testing.T) {
	public, _ := pair()
	id := ID(public)
	if len(id) != 16 || strings.Trim(id, "0123456789abcdef") != "" {
		t.Fatalf("id %q is not 8 bytes of hex", id)
	}
	other := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{4}, ed25519.SeedSize)).Public().(ed25519.PublicKey)
	if ID(other) == id {
		t.Fatal("two keys share an id")
	}
}

func TestPublicRoundTrip(t *testing.T) {
	public, _ := pair()
	got, err := ParsePublic(append([]byte("# the release key\n\n"), FormatPublic(public)...))
	if err != nil || !got.Equal(public) {
		t.Fatalf("got %v, %v", got, err)
	}
}

func TestParsePublicRefuses(t *testing.T) {
	_, private := pair()
	for _, bad := range [][]byte{nil, []byte("# only a comment\n"), []byte("not base64!"), []byte("YWJj\n"), FormatPrivate(private)[:20]} {
		if _, err := ParsePublic(bad); !errors.Is(err, ErrKeyFormat) {
			t.Errorf("%q: got %v", bad, err)
		}
	}
}

func TestPrivateRoundTrip(t *testing.T) {
	_, private := pair()
	got, err := ParsePrivate(FormatPrivate(private))
	if err != nil || !got.Equal(private) {
		t.Fatalf("the private key did not survive: %v", err)
	}
}

// TestParsePrivateRefusesWithoutQuoting gives ParsePrivate a secret of the
// wrong length, made for this run, and insists the refusal does not repeat it.
func TestParsePrivateRefusesWithoutQuoting(t *testing.T) {
	short := make([]byte, ed25519.SeedSize/2)
	if _, err := rand.Read(short); err != nil {
		t.Fatal(err)
	}
	secret := base64.StdEncoding.EncodeToString(short)
	_, err := ParsePrivate([]byte(secret))
	if !errors.Is(err, ErrKeyFormat) {
		t.Fatalf("got %v", err)
	}
	if strings.Contains(err.Error(), secret) {
		t.Fatal("the error quotes the key file")
	}
}

func TestZero(t *testing.T) {
	secret := []byte("secret")
	Zero(secret)
	if !bytes.Equal(secret, make([]byte, 6)) {
		t.Fatal("not zeroed")
	}
	Zero(nil)
}

func TestSignatureRoundTrip(t *testing.T) {
	signature := bytes.Repeat([]byte{5}, ed25519.SignatureSize)
	got, err := DecodeSignature(EncodeSignature(signature))
	if err != nil || !bytes.Equal(got, signature) {
		t.Fatalf("got %v, %v", got, err)
	}
}

func TestDecodeSignatureRefuses(t *testing.T) {
	for _, bad := range []string{"", "!!", EncodeSignature([]byte("short"))} {
		if _, err := DecodeSignature(bad); !errors.Is(err, ErrSignatureFormat) {
			t.Errorf("%q: got %v", bad, err)
		}
	}
}

func TestDecodeLine(t *testing.T) {
	if raw, err := decodeLine([]byte("\n# c\n YWJj \n"), 3); err != nil || string(raw) != "abc" {
		t.Fatalf("got %q, %v", raw, err)
	}
	if _, err := decodeLine([]byte("YWJj"), 4); !errors.Is(err, ErrKeyFormat) {
		t.Fatalf("got %v", err)
	}
}

func BenchmarkID(b *testing.B) {
	public, _ := pair()
	for b.Loop() {
		ID(public)
	}
}

func BenchmarkFormatPublic(b *testing.B) {
	public, _ := pair()
	for b.Loop() {
		FormatPublic(public)
	}
}

func BenchmarkParsePublic(b *testing.B) {
	public, _ := pair()
	text := FormatPublic(public)
	for b.Loop() {
		_, _ = ParsePublic(text)
	}
}

func BenchmarkFormatPrivate(b *testing.B) {
	_, private := pair()
	for b.Loop() {
		FormatPrivate(private)
	}
}

func BenchmarkParsePrivate(b *testing.B) {
	_, private := pair()
	text := FormatPrivate(private)
	for b.Loop() {
		_, _ = ParsePrivate(text)
	}
}

func BenchmarkZero(b *testing.B) {
	secret := make([]byte, 64)
	for b.Loop() {
		Zero(secret)
	}
}

func BenchmarkEncodeSignature(b *testing.B) {
	signature := make([]byte, ed25519.SignatureSize)
	for b.Loop() {
		EncodeSignature(signature)
	}
}

func BenchmarkDecodeSignature(b *testing.B) {
	text := EncodeSignature(make([]byte, ed25519.SignatureSize))
	for b.Loop() {
		_, _ = DecodeSignature(text)
	}
}

func BenchmarkDecodeLine(b *testing.B) {
	text := []byte("# comment\nYWJj\n")
	for b.Loop() {
		_, _ = decodeLine(text, 3)
	}
}
