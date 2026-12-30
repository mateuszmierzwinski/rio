// SPDX-License-Identifier: MIT

package proto

import (
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

func release(version, target string) Release {
	return Release{Manifest: manifest.Manifest{Name: "editor", Version: version, Target: target}}
}

var several = []Release{
	release("1.1.9", "riscv64"), release("1.1.10", "riscv64"), release("1.2.0", "amd64"), release("9.9", "riscv64"),
}

func TestDownloadPath(t *testing.T) {
	got := DownloadPath(manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64"})
	if got != "/dl/editor/1.1.5/riscv64" {
		t.Fatalf("got %q", got)
	}
}

func TestDownloadPathOfEmptyManifestIsNotAFile(t *testing.T) {
	if got := DownloadPath(manifest.Manifest{}); got != "/dl///" {
		t.Fatalf("got %q", got)
	}
}

func TestNewestForTarget(t *testing.T) {
	got, ok := Newest(several, "riscv64")
	if !ok || got.Version != "1.1.10" {
		t.Fatalf("got %q, %v", got.Version, ok)
	}
}

func TestNewestAnyTarget(t *testing.T) {
	got, ok := Newest(several, "")
	if !ok || got.Version != "1.2.0" {
		t.Fatalf("got %q, %v", got.Version, ok)
	}
}

func TestNewestFindsNothing(t *testing.T) {
	if _, ok := Newest(several, "arm64"); ok {
		t.Fatal("found a release for a target that has none")
	}
	if _, ok := Newest([]Release{release("x", "riscv64")}, ""); ok {
		t.Fatal("a malformed version was chosen")
	}
}

func BenchmarkDownloadPath(b *testing.B) {
	m := several[0].Manifest
	for b.Loop() {
		DownloadPath(m)
	}
}

func BenchmarkNewest(b *testing.B) {
	for b.Loop() {
		Newest(several, "riscv64")
	}
}
