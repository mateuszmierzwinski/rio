package nanog

import (
	"strings"
	"testing"
)

func TestIndexRunes(t *testing.T) {
	s := []rune("zażółć gęślą")
	if indexRunes(s, []rune("gęś"), 0) != 7 || indexRunes(s, []rune("x"), 0) != -1 || indexRunes(s, []rune("a"), 0) != 1 || indexRunes(s, []rune("ą"), 8) != 11 {
		t.Fatal("indexRunes")
	}
}

func TestWidthsAndColumns(t *testing.T) {
	line := []rune("a\tb\x01c")
	if screenCol(line, 1) != 1 || screenCol(line, 2) != 8 || screenCol(line, 4) != 11 || screenCol(line, 99) != 12 {
		t.Fatalf("screenCol: %d %d %d", screenCol(line, 2), screenCol(line, 4), screenCol(line, 99))
	}
}

func TestPercent(t *testing.T) {
	if percent(1, 4) != 25 || percent(0, 0) != 100 {
		t.Fatal("percent")
	}
}

func TestBarsFitTheWidth(t *testing.T) {
	if got := titleBar("f.txt", true, 40); len([]rune(got)) != 40 || !strings.Contains(got, "f.txt") || !strings.Contains(got, "Modified") {
		t.Fatalf("title %q", got)
	}
	if got := statusLine(nil, "", 40); got != "" {
		t.Fatalf("empty status %q", got)
	}
	if got := statusLine(&prompt{label: "Search: ", answer: []rune("x")}, "ignored", 40); !strings.Contains(got, "Search: x") {
		t.Fatalf("prompt %q", got)
	}
	if got := shortcutLine(shortcuts[0], 80); !strings.Contains(got, "Write Out") {
		t.Fatalf("shortcuts %q", got)
	}
}

func BenchmarkIndexRunes(b *testing.B) {
	s, term := []rune(strings.Repeat("abcdefgh", 20)+"needle"), []rune("needle")
	for b.Loop() {
		indexRunes(s, term, 0)
	}
}

func BenchmarkScreenCol(b *testing.B) {
	line := []rune("\tfunc main() {\t// a comment")
	for b.Loop() {
		screenCol(line, len(line))
	}
}

func BenchmarkPercent(b *testing.B) {
	for b.Loop() {
		percent(37, 120)
	}
}

func BenchmarkItoa(b *testing.B) {
	for b.Loop() {
		itoa(12345)
	}
}
