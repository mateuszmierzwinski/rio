// SPDX-License-Identifier: MIT

package hub

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

func TestValidDescription(t *testing.T) {
	for _, good := range []string{"", "A text editor", "<b>édition</b> & more", strings.Repeat("a", 200)} {
		if !ValidDescription(good) {
			t.Errorf("%q refused", good)
		}
	}
	for _, bad := range []string{"two\nlines", "esc\x1b[2J", "nul\x00", "\xff\xfe", strings.Repeat("a", 201)} {
		if ValidDescription(bad) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func rel(name, version, target string) proto.Release {
	return proto.Release{Manifest: manifest.Manifest{Name: name, Version: version, Target: target}}
}

func TestGroup(t *testing.T) {
	index := Group([]proto.Release{
		rel("shell", "1.0.2", "riscv64"), rel("editor", "1.0.9", "riscv64"),
		rel("editor", "1.0.10", "riscv64"), rel("editor", "1.0.10", "amd64"),
	})
	if len(index.Programs) != 2 || index.Programs[0].Name != "editor" || index.Programs[1].Name != "shell" {
		t.Fatalf("programs: %+v", index.Programs)
	}
	got := index.Programs[0].Releases
	if got[0].Version != "1.0.10" || got[0].Target != "amd64" || got[1].Target != "riscv64" || got[2].Version != "1.0.9" {
		t.Fatalf("order: %+v", got)
	}
}

func TestGroupOfNothing(t *testing.T) {
	if index := Group(nil); index.Programs == nil || len(index.Programs) != 0 {
		t.Fatalf("got %+v", index)
	}
}

func TestNewestFirst(t *testing.T) {
	if newestFirst(rel("a", "1.0.1", "x"), rel("a", "1.0.2", "x")) <= 0 {
		t.Fatal("the older release sorts first")
	}
	if newestFirst(rel("a", "1.0.1", "x"), rel("a", "1.0.1", "x")) != 0 {
		t.Fatal("equal releases are not equal")
	}
}

func BenchmarkValidDescription(b *testing.B) {
	for b.Loop() {
		ValidDescription("A text editor for the board")
	}
}

func BenchmarkGroup(b *testing.B) {
	releases := []proto.Release{rel("shell", "1.0.2", "riscv64"), rel("editor", "1.0.9", "riscv64"), rel("editor", "1.0.10", "riscv64")}
	for b.Loop() {
		Group(releases)
	}
}

func BenchmarkNewestFirst(b *testing.B) {
	x, y := rel("a", "1.0.1", "x"), rel("a", "1.0.2", "x")
	for b.Loop() {
		newestFirst(x, y)
	}
}
