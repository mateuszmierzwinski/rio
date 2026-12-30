// SPDX-License-Identifier: MIT

package localfiles

import (
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"testing"
)

func TestSecretsRead(t *testing.T) {
	path := filepath.Join(t.TempDir(), "token")
	if err := os.WriteFile(path, []byte("the-token\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if got, err := Secrets().Read(path); err != nil || string(got) != "the-token\n" {
		t.Fatalf("got %q, %v", got, err)
	}
}

func TestSecretsRefuse(t *testing.T) {
	dir := t.TempDir()
	open, large := filepath.Join(dir, "open"), filepath.Join(dir, "large")
	if err := os.WriteFile(open, []byte("secret"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(large, bytes.Repeat([]byte{1}, maxSecret+1), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := Secrets().Read(open); !errors.Is(err, ErrSecretMode) {
		t.Errorf("readable by others: got %v", err)
	}
	if _, err := Secrets().Read(large); !errors.Is(err, ErrSecretSize) {
		t.Errorf("too large: got %v", err)
	}
	if _, err := Secrets().Read(filepath.Join(dir, "absent")); err == nil {
		t.Error("a missing secret was read")
	}
}

func TestKeyWriter(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "keys")
	pair, err := KeyWriter().Write(dir, "0123456789abcdef", []byte("private\n"), []byte("public\n"))
	if err != nil {
		t.Fatal(err)
	}
	info, err := os.Stat(pair.PrivatePath)
	if err != nil || info.Mode().Perm() != 0o600 || filepath.Base(pair.PublicPath) != "0123456789abcdef.pub" {
		t.Fatalf("private key mode %v, %v", info.Mode(), err)
	}
	if got, err := Secrets().Read(pair.PrivatePath); err != nil || string(got) != "private\n" {
		t.Fatalf("the written key cannot be read back: %q, %v", got, err)
	}
}

func TestKeyWriterNeverReplacesAKey(t *testing.T) {
	dir := t.TempDir()
	if _, err := KeyWriter().Write(dir, "0123", []byte("first"), []byte("pub")); err != nil {
		t.Fatal(err)
	}
	if _, err := KeyWriter().Write(dir, "0123", []byte("second"), []byte("pub")); !errors.Is(err, ErrKeyExists) {
		t.Fatalf("got %v", err)
	}
	if got, _ := os.ReadFile(filepath.Join(dir, "0123.key")); string(got) != "first" {
		t.Fatal("the first key was overwritten")
	}
}

func TestArtifacts(t *testing.T) {
	path := filepath.Join(t.TempDir(), "editor")
	if err := os.WriteFile(path, []byte("the editor"), 0o755); err != nil {
		t.Fatal(err)
	}
	file, err := Artifacts().Open(path)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = file.Close() }()
	first, _ := io.ReadAll(file)
	if _, err := file.Seek(0, io.SeekStart); err != nil {
		t.Fatal(err)
	}
	if second, _ := io.ReadAll(file); string(first) != "the editor" || !bytes.Equal(first, second) {
		t.Fatal("the artifact does not read the same twice")
	}
	if _, err := Artifacts().Open(path + ".absent"); err == nil {
		t.Fatal("a missing artifact was opened")
	}
}
