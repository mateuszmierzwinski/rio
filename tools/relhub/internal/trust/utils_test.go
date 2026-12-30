// SPDX-License-Identifier: MIT

package trust

import (
	"bytes"
	"crypto/ed25519"
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

var sample = manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64", SHA256: strings.Repeat("0", 64), Size: 1}

func key(seed byte) (ed25519.PublicKey, ed25519.PrivateKey) {
	private := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{seed}, ed25519.SeedSize))
	return private.Public().(ed25519.PublicKey), private
}

func TestCheckAccepts(t *testing.T) {
	public, private := key(1)
	if err := Check(NewRing(public), sample, keys.ID(public), manifest.Sign(private, sample)); err != nil {
		t.Fatal(err)
	}
}

func TestCheckRefusesUntrustedKey(t *testing.T) {
	trusted, _ := key(1)
	stranger, strangerPrivate := key(2)
	err := Check(NewRing(trusted), sample, keys.ID(stranger), manifest.Sign(strangerPrivate, sample))
	if !errors.Is(err, ErrUntrustedKey) {
		t.Fatalf("got %v", err)
	}
}

// A stranger's signature presented under a trusted key's id is still refused.
func TestCheckRefusesBorrowedKeyID(t *testing.T) {
	trusted, _ := key(1)
	_, strangerPrivate := key(2)
	err := Check(NewRing(trusted), sample, keys.ID(trusted), manifest.Sign(strangerPrivate, sample))
	if !errors.Is(err, ErrBadSignature) {
		t.Fatalf("got %v", err)
	}
}

func TestCheckRefusesChangedManifest(t *testing.T) {
	public, private := key(1)
	signature := manifest.Sign(private, sample)
	changed := sample
	changed.Size = 2
	if err := Check(NewRing(public), changed, keys.ID(public), signature); !errors.Is(err, ErrBadSignature) {
		t.Fatalf("got %v", err)
	}
}

func TestRing(t *testing.T) {
	first, _ := key(1)
	second, _ := key(2)
	ring := NewRing(first, second, first)
	if ring.Len() != 2 {
		t.Fatalf("len %d", ring.Len())
	}
	if _, ok := ring.Lookup("0000000000000000"); ok {
		t.Fatal("an unknown id was found")
	}
	if NewRing().Len() != 0 {
		t.Fatal("an empty ring is not empty")
	}
}

func BenchmarkCheck(b *testing.B) {
	public, private := key(1)
	ring, id, signature := NewRing(public), keys.ID(public), manifest.Sign(private, sample)
	for b.Loop() {
		_ = Check(ring, sample, id, signature)
	}
}
