package pager

import (
	"bufio"
	"strings"
	"testing"
)

func TestReadLine(t *testing.T) {
	r := bufio.NewReaderSize(strings.NewReader("a\r\nbb\nlong-line"), 16)
	for _, want := range []string{"a", "bb", "long-line"} {
		got, n, err := readLine(r)
		if got != want || n == 0 {
			t.Fatalf("%q %d %v, want %q", got, n, err, want)
		}
	}
	if _, n, err := readLine(r); n != 0 || err == nil {
		t.Fatalf("after the end: %d %v", n, err)
	}
}

func TestTrimLineEnd(t *testing.T) {
	for in, want := range map[string]string{"a\n": "a", "a\r\n": "a", "a": "a", "a\r": "a", "": "", "\n": ""} {
		if got := trimLineEnd(in); got != want {
			t.Errorf("%q: %q", in, got)
		}
	}
}

func TestLayoutLine(t *testing.T) {
	if got := layoutLine("abcdefg", 3, false, nil); strings.Join(got, "|") != "abc|def|g" {
		t.Errorf("wrap: %q", got)
	}
	if got := layoutLine("abcdefg", 3, true, nil); strings.Join(got, "|") != "abc" {
		t.Errorf("chop: %q", got)
	}
	if got := layoutLine("", 3, false, nil); len(got) != 1 || got[0] != "" {
		t.Errorf("empty: %q", got)
	}
	if got := layoutLine("a\tb", 20, false, nil); got[0] != "a       b" {
		t.Errorf("tab: %q", got)
	}
	got := layoutLine("abcdef", 4, false, [][]int{{2, 5}})
	want := []string{"ab" + highlightOn + "cd" + highlightOff, highlightOn + "e" + highlightOff + "f"}
	if strings.Join(got, "|") != strings.Join(want, "|") {
		t.Errorf("highlight across the wrap: %q", got)
	}
}

func TestCloseRowAndHighlights(t *testing.T) {
	var b strings.Builder
	b.WriteString("x")
	if closeRow(&b, true) != "x"+highlightOff || b.Len() != 0 {
		t.Error("closeRow")
	}
	if !reopenHighlight(&b, true) || b.String() != highlightOn || reopenHighlight(&strings.Builder{}, false) {
		t.Error("reopenHighlight")
	}
	if highlightSwitch(true) != highlightOn || highlightSwitch(false) != highlightOff {
		t.Error("highlightSwitch")
	}
}

func TestInMatch(t *testing.T) {
	m := [][]int{{1, 3}, {5, 6}}
	for i, want := range []bool{false, true, true, false, false, true, false} {
		if inMatch(m, i) != want {
			t.Errorf("%d", i)
		}
	}
}

func TestCompilePattern(t *testing.T) {
	if !compilePattern("a.c", false).MatchString("abc") {
		t.Error("a regular expression")
	}
	if !compilePattern("x[", false).MatchString("ax[b") || compilePattern("x[", false).MatchString("x") {
		t.Error("an invalid one is literal")
	}
	if !compilePattern("ABC", true).MatchString("abc") || compilePattern("ABC", false).MatchString("abc") {
		t.Error("case")
	}
}

func TestPercent(t *testing.T) {
	if percent(1, 4) != 25 || percent(0, 0) != 100 || percent(9, 4) != 100 {
		t.Error("percent")
	}
}

func BenchmarkReadLine(b *testing.B) {
	for b.Loop() {
		_, _, _ = readLine(bufio.NewReader(strings.NewReader("a line of text\n")))
	}
}

func BenchmarkTrimLineEnd(b *testing.B) {
	for b.Loop() {
		trimLineEnd("line\r\n")
	}
}

func BenchmarkLayoutLine(b *testing.B) {
	line := strings.Repeat("word\t", 40)
	for b.Loop() {
		layoutLine(line, 80, false, [][]int{{5, 9}})
	}
}

func BenchmarkCloseRow(b *testing.B) {
	var sb strings.Builder
	for b.Loop() {
		sb.WriteString("row")
		closeRow(&sb, true)
	}
}

func BenchmarkReopenHighlight(b *testing.B) {
	var sb strings.Builder
	for b.Loop() {
		reopenHighlight(&sb, false)
	}
}

func BenchmarkHighlightSwitch(b *testing.B) {
	for b.Loop() {
		highlightSwitch(true)
	}
}

func BenchmarkInMatch(b *testing.B) {
	m := [][]int{{1, 3}, {5, 6}, {9, 12}}
	for b.Loop() {
		inMatch(m, 10)
	}
}

func BenchmarkCompilePattern(b *testing.B) {
	for b.Loop() {
		compilePattern("err(or)?", true)
	}
}

func BenchmarkPercent(b *testing.B) {
	for b.Loop() {
		percent(37, 120)
	}
}
