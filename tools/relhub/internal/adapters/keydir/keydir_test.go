// SPDX-License-Identifier: MIT

package keydir

import (
	"bytes"
	"crypto/ed25519"
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
)

func public(seed byte) ed25519.PublicKey {
	return ed25519.NewKeyFromSeed(bytes.Repeat([]byte{seed}, ed25519.SeedSize)).Public().(ed25519.PublicKey)
}

func write(t *testing.T, dir, name string, content []byte) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(dir, name), content, 0o600); err != nil {
		t.Fatal(err)
	}
}

func TestLoad(t *testing.T) {
	dir := t.TempDir()
	write(t, dir, "matt.pub", keys.FormatPublic(public(1)))
	write(t, dir, "second.pub", keys.FormatPublic(public(2)))
	write(t, dir, "README", []byte("not a key"))
	if err := os.Mkdir(filepath.Join(dir, "dir.pub"), 0o700); err != nil {
		t.Fatal(err)
	}
	ring, err := Load(dir)
	if err != nil || ring.Len() != 2 {
		t.Fatalf("got %v, %v", ring, err)
	}
	if _, ok := ring.Lookup(keys.ID(public(1))); !ok {
		t.Fatal("an installed key is not trusted")
	}
}

func TestLoadRefusesABrokenKey(t *testing.T) {
	dir := t.TempDir()
	write(t, dir, "broken.pub", []byte("garbage"))
	if _, err := Load(dir); !errors.Is(err, ErrKeyFile) {
		t.Fatalf("got %v", err)
	}
}

func TestLoadOfAMissingDirectoryFails(t *testing.T) {
	if _, err := Load(filepath.Join(t.TempDir(), "absent")); err == nil {
		t.Fatal("a missing key directory was accepted")
	}
}

func TestLoadOfAnEmptyDirectoryTrustsNobody(t *testing.T) {
	ring, err := Load(t.TempDir())
	if err != nil || ring.Len() != 0 {
		t.Fatalf("got %v, %v", ring, err)
	}
}
