package sealed

import (
	"bytes"
	"encoding/base64"
	"errors"
	"strings"
	"testing"
)

func testBox(t testing.TB) Box {
	b, err := New(bytes.Repeat([]byte{7}, KeyBytes))
	if err != nil {
		t.Fatal(err)
	}
	return b
}

func TestSealOpensOnlyUnderTheSameName(t *testing.T) {
	b := testBox(t)
	tok, err := b.Seal([]byte("app-password"), []byte("mail.password"))
	if err != nil {
		t.Fatal(err)
	}
	if got, err := b.Open(tok, []byte("mail.password")); err != nil || string(got) != "app-password" {
		t.Fatalf("open: %q %v", got, err)
	}
	if _, err := b.Open(tok, []byte("caldav.password")); !errors.Is(err, ErrMalformed) {
		t.Fatalf("a token moved to another name must not open, got %v", err)
	}
	if _, err := b.Decrypt(tok); !errors.Is(err, ErrMalformed) {
		t.Fatalf("a named token must not open without its name, got %v", err)
	}
}

func TestEncryptIsFreshAndTamperEvident(t *testing.T) {
	b := testBox(t)
	t1, _ := b.Encrypt([]byte("x"))
	t2, _ := b.Encrypt([]byte("x"))
	if t1 == t2 {
		t.Fatal("two seals of one value must differ (fresh nonce)")
	}
	raw, _ := base64.StdEncoding.DecodeString(t1)
	raw[len(raw)-1] ^= 1
	for _, bad := range []string{base64.StdEncoding.EncodeToString(raw), "!!", "", base64.StdEncoding.EncodeToString([]byte{1, 2})} {
		if _, err := b.Decrypt(bad); !errors.Is(err, ErrMalformed) {
			t.Fatalf("%q must be ErrMalformed, got %v", bad, err)
		}
	}
}

func TestKeys(t *testing.T) {
	if _, err := New([]byte("short")); !errors.Is(err, ErrKeyLength) {
		t.Fatal("a short key must be refused")
	}
	k, err := NewKey()
	if err != nil || len(k) != 2*KeyBytes {
		t.Fatalf("NewKey: %q %v", k, err)
	}
	if b, err := KeyFromEnv(k); err != nil || len(b) != KeyBytes {
		t.Fatalf("hex key: %v", err)
	}
	if b, err := KeyFromEnv(base64.StdEncoding.EncodeToString(bytes.Repeat([]byte{1}, KeyBytes))); err != nil || len(b) != KeyBytes {
		t.Fatalf("base64 key: %v", err)
	}
	if b, err := KeyFromEnv(""); b != nil || err != nil {
		t.Fatal("empty means no vault")
	}
	if _, err := KeyFromEnv(strings.Repeat("z", 10)); !errors.Is(err, ErrKeyLength) {
		t.Fatal("garbage must be refused")
	}
}

func BenchmarkSealOpen(b *testing.B) {
	box := testBox(b)
	for b.Loop() {
		tok, _ := box.Seal([]byte("secret"), []byte("name"))
		_, _ = box.Open(tok, []byte("name"))
	}
}

func BenchmarkKeyFromEnv(b *testing.B) {
	k, _ := NewKey()
	for b.Loop() {
		_, _ = KeyFromEnv(k)
	}
}
