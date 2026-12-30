// SPDX-License-Identifier: MIT

package client

import (
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

func TestPrintable(t *testing.T) {
	if got := Printable("A text editor, édition 2"); got != "A text editor, édition 2" {
		t.Fatalf("got %q", got)
	}
}

func TestPrintableDefusesTerminalEscapes(t *testing.T) {
	cases := map[string]string{
		"\x1b[2Jcleared":         "?[2Jcleared",
		"two\nlines\r":           "two?lines?",
		"nul\x00":                "nul?",
		"bad\xffutf8":            "bad?utf8",
		strings.Repeat("a", 300): strings.Repeat("a", 200),
		"\u202eright-to-left":    "?right-to-left",
	}
	for in, want := range cases {
		if got := Printable(in); got != want {
			t.Errorf("%q: got %q, want %q", in, got, want)
		}
	}
}

func entry(name, version, target string) proto.Release {
	return proto.Release{Manifest: manifest.Manifest{Name: name, Version: version, Target: target, SHA256: strings.Repeat("a", 64)}}
}

func indexOf(under string, releases ...proto.Release) proto.Index {
	return proto.Index{Programs: []proto.Program{{Name: "other"}, {Name: under, Releases: releases}}}
}

func TestPick(t *testing.T) {
	index := indexOf("editor", entry("editor", "1.1.5", "riscv64"), entry("editor", "1.1.10", "riscv64"), entry("editor", "2.0.0", "amd64"))
	got, err := Pick(index, "editor", "riscv64")
	if err != nil || got.Version != "1.1.10" {
		t.Fatalf("got %+v, %v", got, err)
	}
}

func TestPickRefuses(t *testing.T) {
	broken := entry("editor", "1.1.5", "riscv64")
	broken.SHA256 = "not a digest"
	cases := []struct {
		index proto.Index
		want  error
	}{
		{indexOf("shell", entry("shell", "1.1.5", "riscv64")), ErrNoRelease},
		{indexOf("editor", entry("editor", "1.1.5", "amd64")), ErrNoRelease},
		{indexOf("editor", entry("shell", "1.1.5", "riscv64")), ErrForeignRelease},
		{indexOf("editor", entry("editor", "1.1.5", "riscv64"), entry("shell", "0.0.1", "amd64")), ErrForeignRelease},
		{indexOf("editor", broken), manifest.ErrDigest},
		{proto.Index{}, ErrNoRelease},
	}
	for i, c := range cases {
		if _, err := Pick(c.index, "editor", "riscv64"); !errors.Is(err, c.want) {
			t.Errorf("case %d: want %v, got %v", i, c.want, err)
		}
	}
}

func TestNewestValid(t *testing.T) {
	if got, err := newestValid([]proto.Release{entry("editor", "1.1.5", "riscv64")}, "riscv64"); err != nil || got.Version != "1.1.5" {
		t.Fatalf("got %+v, %v", got, err)
	}
	if _, err := newestValid(nil, "riscv64"); !errors.Is(err, ErrNoRelease) {
		t.Fatalf("got %v", err)
	}
}

func TestRows(t *testing.T) {
	escape := entry("editor", "1.1.6", "riscv64")
	escape.Description = "nice\x1b[31m"
	index := proto.Index{Programs: []proto.Program{
		{Name: "editor", Releases: []proto.Release{escape}},
		{Name: "\x1b[2J", Releases: []proto.Release{entry("x", "1.0.0", "riscv64")}},
		{Name: "amd-only", Releases: []proto.Release{entry("amd-only", "1.0.0", "amd64")}},
	}}
	rows := Rows(index, map[string]string{"editor": "1.1.5", "local": "0.0.1"}, "riscv64")
	if len(rows) != 2 || rows[0].Name != "editor" || rows[1].Name != "local" {
		t.Fatalf("rows: %+v", rows)
	}
	if rows[0].Available != "1.1.6" || rows[0].Installed != "1.1.5" || rows[0].Description != "nice?[31m" || rows[1].Available != "" {
		t.Fatalf("rows: %+v", rows)
	}
}

func TestRowsOfNothing(t *testing.T) {
	if rows := Rows(proto.Index{}, nil, "riscv64"); len(rows) != 0 {
		t.Fatalf("rows: %+v", rows)
	}
}

func TestSortedRows(t *testing.T) {
	rows := sortedRows(map[string]Row{"b": {Name: "b"}, "a": {Name: "a"}})
	if len(rows) != 2 || rows[0].Name != "a" {
		t.Fatalf("rows: %+v", rows)
	}
	if len(sortedRows(nil)) != 0 {
		t.Fatal("rows of nothing")
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		Printable("A text editor for the board\x1b[0m")
	}
}

func BenchmarkPick(b *testing.B) {
	index := indexOf("editor", entry("editor", "1.1.5", "riscv64"), entry("editor", "1.1.10", "riscv64"))
	for b.Loop() {
		_, _ = Pick(index, "editor", "riscv64")
	}
}

func BenchmarkNewestValid(b *testing.B) {
	releases := []proto.Release{entry("editor", "1.1.5", "riscv64")}
	for b.Loop() {
		_, _ = newestValid(releases, "riscv64")
	}
}

func BenchmarkRows(b *testing.B) {
	index := indexOf("editor", entry("editor", "1.1.5", "riscv64"))
	installed := map[string]string{"editor": "1.1.4"}
	for b.Loop() {
		Rows(index, installed, "riscv64")
	}
}

func BenchmarkSortedRows(b *testing.B) {
	rows := map[string]Row{"b": {Name: "b"}, "a": {Name: "a"}}
	for b.Loop() {
		sortedRows(rows)
	}
}
