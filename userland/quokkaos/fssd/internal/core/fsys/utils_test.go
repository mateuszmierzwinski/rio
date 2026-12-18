package fsys

import (
	"errors"
	"strings"
	"testing"
)

func TestCleanAccepts(t *testing.T) {
	cases := map[string]string{
		"":             "",
		"/":            "",
		"a/b.txt":      "a/b.txt",
		"/a//b/./c":    "a/b/c",
		"zażółć/ü.mp4": "zażółć/ü.mp4",
		"dir/.hidden":  "dir/.hidden",
		"a/..b/c..":    "a/..b/c..",
	}
	for in, want := range cases {
		got, err := Clean(in)
		if err != nil || got != want {
			t.Errorf("Clean(%q) = %q, %v; want %q", in, got, err, want)
		}
	}
}

func TestCleanRefuses(t *testing.T) {
	for _, in := range []string{
		"..", "../etc/passwd", "a/../../b", "a/..", "a\x00b", "a\\..\\b", "a\nb",
		".fssd", "x/.FSSD/y", "\xff", strings.Repeat("a", 256), strings.Repeat("a/", 2049),
	} {
		if _, err := Clean(in); !errors.Is(err, ErrInvalidName) {
			t.Errorf("Clean(%q) err = %v; want ErrInvalidName", in, err)
		}
	}
}

func TestParentBaseJoin(t *testing.T) {
	if Parent("a/b/c") != "a/b" || Parent("a") != "" {
		t.Fatal("Parent")
	}
	if Base("a/b/c") != "c" || Base("") != "/" || Base("a") != "a" {
		t.Fatal("Base")
	}
	if Join("", "a") != "a" || Join("a", "b") != "a/b" {
		t.Fatal("Join")
	}
}

func TestValidStageKey(t *testing.T) {
	if !ValidStageKey("up-1_A") || ValidStageKey("") || ValidStageKey("a/b") || ValidStageKey("..") ||
		ValidStageKey(strings.Repeat("k", 65)) {
		t.Fatal("ValidStageKey")
	}
}

func TestCanWrite(t *testing.T) {
	if CanWrite(PermRead) || CanWrite(PermNone) || !CanWrite(PermWrite) {
		t.Fatal("CanWrite")
	}
}

func BenchmarkClean(b *testing.B) {
	for b.Loop() {
		_, _ = Clean("/photos/2026/../x/./holiday/IMG_0001.jpg")
	}
}

func BenchmarkParent(b *testing.B) {
	for b.Loop() {
		_ = Parent("photos/2026/holiday/IMG_0001.jpg")
	}
}

func BenchmarkBase(b *testing.B) {
	for b.Loop() {
		_ = Base("photos/2026/holiday/IMG_0001.jpg")
	}
}

func BenchmarkJoin(b *testing.B) {
	for b.Loop() {
		_ = Join("photos/2026", "IMG_0001.jpg")
	}
}

func BenchmarkValidStageKey(b *testing.B) {
	for b.Loop() {
		_ = ValidStageKey("upload-0123456789abcdef")
	}
}

func BenchmarkCanWrite(b *testing.B) {
	for b.Loop() {
		_ = CanWrite(PermRead)
	}
}
