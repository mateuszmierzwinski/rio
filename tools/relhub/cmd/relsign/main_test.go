// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

var ctx = context.Background()

// keyIn makes a key pair in a new directory and returns the private key's path.
func keyIn(t *testing.T) (string, string) {
	t.Helper()
	dir := filepath.Join(t.TempDir(), "keys")
	var out bytes.Buffer
	if err := run(ctx, []string{"keygen", "-out", dir}, &out); err != nil {
		t.Fatal(err)
	}
	found, _ := filepath.Glob(filepath.Join(dir, "*.key"))
	if len(found) != 1 {
		t.Fatalf("keygen wrote %v", found)
	}
	return found[0], out.String()
}

func artifactIn(t *testing.T) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "editor")
	if err := os.WriteFile(path, []byte("the editor"), 0o755); err != nil {
		t.Fatal(err)
	}
	return path
}

func TestKeygenThenSign(t *testing.T) {
	key, said := keyIn(t)
	secret, _ := os.ReadFile(key)
	if strings.Contains(said, strings.TrimSpace(string(secret))) || !strings.Contains(said, key) {
		t.Fatalf("keygen said:\n%s", said)
	}
	var out bytes.Buffer
	arguments := []string{"sign", "-key", key, "-name", "editor", "-version", "1.1.5", "-file", artifactIn(t)}
	if err := run(ctx, arguments, &out); err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"name: editor\n", "target: riscv64\n", "size: 10\n", "signature: "} {
		if !strings.Contains(out.String(), want) {
			t.Errorf("sign did not print %q", want)
		}
	}
	if strings.Contains(out.String(), strings.TrimSpace(string(secret))) {
		t.Fatal("sign printed the private key")
	}
}

func TestUsageErrors(t *testing.T) {
	commands := [][]string{
		nil, {"frobnicate"}, {"keygen"}, {"keygen", "-out"}, {"keygen", "-out", "d", "extra"},
		{"sign", "-name", "editor"}, {"sign", "-no-such-flag"},
		{"publish", "-key", "k", "-name", "editor", "-version", "1.1.5", "-file", "f"},
	}
	for _, arguments := range commands {
		if err := run(ctx, arguments, &bytes.Buffer{}); !errors.Is(err, errUsage) {
			t.Errorf("%v: got %v", arguments, err)
		}
	}
}

func TestSignFailuresAreNotUsageErrors(t *testing.T) {
	key, _ := keyIn(t)
	err := run(ctx, []string{"sign", "-key", key, "-name", "Editor", "-version", "1.1.5", "-file", artifactIn(t)}, &bytes.Buffer{})
	if err == nil || errors.Is(err, errUsage) {
		t.Fatalf("got %v", err)
	}
}

func TestPublishRefusesABadHubBeforeReadingAnything(t *testing.T) {
	arguments := []string{"publish", "-hub", "ftp://hub", "-token-file", "/absent", "-key", "/absent", "-name", "editor", "-version", "1.1.5", "-file", "/absent"}
	if err := run(ctx, arguments, &bytes.Buffer{}); err == nil || errors.Is(err, errUsage) {
		t.Fatalf("got %v", err)
	}
}
