// SPDX-License-Identifier: MIT

package diskstore

import (
	"encoding/json"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

var good = manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64", SHA256: strings.Repeat("a", 64), Size: 3}

func TestReleasePath(t *testing.T) {
	if got := releasePath("/data", good); got != filepath.Join("/data", "editor", "1.1.5", "riscv64") {
		t.Fatalf("got %q", got)
	}
}

func TestReleasePathRefusesPathTricks(t *testing.T) {
	bad := []manifest.Manifest{
		{Name: "..", Version: "1.1.5", Target: "riscv64"},
		{Name: "editor", Version: "..", Target: "riscv64"},
		{Name: "editor", Version: "1.1.5", Target: "../../x"},
		{Name: "/etc", Version: "1.1.5", Target: "riscv64"},
		{Name: "a\x00b", Version: "1.1.5", Target: "riscv64"},
		{},
	}
	for _, wanted := range bad {
		if got := releasePath("/data", wanted); got != "" {
			t.Errorf("%+v became the path %q", wanted, got)
		}
	}
}

func TestDecodeRelease(t *testing.T) {
	text, _ := json.Marshal(proto.Release{Manifest: good, KeyID: "k"})
	if release, ok := decodeRelease(text, good); !ok || release.KeyID != "k" {
		t.Fatalf("got %+v, %v", release, ok)
	}
}

func TestDecodeReleaseRefuses(t *testing.T) {
	elsewhere := good
	elsewhere.Name = "shell"
	invalid := good
	invalid.SHA256 = "x"
	invalidText, _ := json.Marshal(proto.Release{Manifest: invalid})
	goodText, _ := json.Marshal(proto.Release{Manifest: good})
	if _, ok := decodeRelease([]byte("{not json"), good); ok {
		t.Error("garbage was accepted")
	}
	if _, ok := decodeRelease(invalidText, invalid); ok {
		t.Error("an invalid manifest was accepted")
	}
	if _, ok := decodeRelease(goodText, elsewhere); ok {
		t.Error("a release found in another release's directory was accepted")
	}
}

func BenchmarkReleasePath(b *testing.B) {
	for b.Loop() {
		releasePath("/data", good)
	}
}

func BenchmarkDecodeRelease(b *testing.B) {
	text, _ := json.Marshal(proto.Release{Manifest: good})
	for b.Loop() {
		decodeRelease(text, good)
	}
}
