package termtext

import (
	"strings"
	"testing"
)

func TestRuneWidth(t *testing.T) {
	if RuneWidth('\t', 0) != 8 || RuneWidth('\t', 3) != 5 || RuneWidth('\x01', 0) != 2 || RuneWidth(0x7f, 0) != 2 || RuneWidth('ż', 0) != 1 || RuneWidth(0x9b, 0) != 8 || RuneWidth(0xa0, 0) != 1 {
		t.Fatal("RuneWidth")
	}
}

func TestVisible(t *testing.T) {
	if Visible('\x01', 0) != "^A" || Visible(0x7f, 0) != "^?" || Visible('\t', 6) != "  " || Visible('x', 0) != "x" || Visible('\x1b', 0) != "^[" || Visible(0x9b, 0) != "<U+009B>" || Visible(0x85, 0) != "<U+0085>" {
		t.Fatal("Visible")
	}
}

func TestClipShowsAWindowOfTheLine(t *testing.T) {
	line := []rune("0123456789")
	if Clip(line, 2, 4) != "2345" || Clip(line, 8, 10) != "89" || Clip(line, 20, 5) != "" {
		t.Fatalf("Clip: %q %q", Clip(line, 2, 4), Clip(line, 8, 10))
	}
	if Clip([]rune("\tx"), 0, 9) != strings.Repeat(" ", 8)+"x" {
		t.Fatalf("tab: %q", Clip([]rune("\tx"), 0, 9))
	}
}

func BenchmarkRuneWidth(b *testing.B) {
	for b.Loop() {
		RuneWidth('\t', 3)
	}
}

func BenchmarkVisible(b *testing.B) {
	for b.Loop() {
		Visible('\x01', 0)
	}
}

func BenchmarkClip(b *testing.B) {
	line := []rune(strings.Repeat("x\ty", 40))
	for b.Loop() {
		Clip(line, 10, 80)
	}
}

func TestIsC1(t *testing.T) {
	for r, want := range map[rune]bool{0x7f: false, 0x80: true, 0x9b: true, 0x9f: true, 0xa0: false, 'x': false} {
		if isC1(r) != want {
			t.Errorf("%U", r)
		}
	}
}

func BenchmarkIsC1(b *testing.B) {
	for b.Loop() {
		isC1(0x9b)
	}
}
