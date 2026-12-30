// SPDX-License-Identifier: MIT

package publisher

import (
	"bytes"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

func TestWriteRelease(t *testing.T) {
	var out bytes.Buffer
	release := proto.Release{Manifest: manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64", SHA256: "aa", Size: 3}, Signature: "c2ln", KeyID: "0123"}
	if err := WriteRelease(&out, release); err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"name: editor\n", "version: 1.1.5\n", "size: 3\n", "key_id: 0123\n", "signature: c2ln\n"} {
		if !strings.Contains(out.String(), want) {
			t.Errorf("lacks %q in:\n%s", want, out.String())
		}
	}
}

func TestWriteKeyPair(t *testing.T) {
	var out bytes.Buffer
	if err := WriteKeyPair(&out, KeyPair{ID: "0123", PrivatePath: "/k/0123.key", PublicPath: "/k/0123.pub"}); err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(out.String(), "/k/0123.key") || !strings.Contains(out.String(), "/k/0123.pub") {
		t.Fatalf("got:\n%s", out.String())
	}
}
