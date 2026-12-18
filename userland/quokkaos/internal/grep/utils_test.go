package grep

import (
	"bufio"
	"reflect"
	"strings"
	"testing"
)

func TestContextOrDefault(t *testing.T) {
	if contextOrDefault(3, 5) != 3 || contextOrDefault(notGiven, 5) != 5 {
		t.Error("given values")
	}
	if contextOrDefault(notGiven, notGiven) != 0 || contextOrDefault(0, 5) != 0 {
		t.Error("defaults")
	}
}

func TestNormalizeArgs(t *testing.T) {
	got := normalizeArgs([]string{"-5", "--color", "-e", "-3", "-ie", "-7", "x", "--", "-2"})
	want := []string{"-C", "5", "--color=auto", "-e", "-3", "-ie", "-7", "x", "--", "-2"}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("got %q", got)
	}
	if got := normalizeArgs([]string{"-x5", "-", "-e"}); !reflect.DeepEqual(got, []string{"-x5", "-", "-e"}) {
		t.Errorf("untouched %q", got)
	}
}

func TestIsContextNumber(t *testing.T) {
	if !isContextNumber("-3") || !isContextNumber("-10") {
		t.Error("numbers")
	}
	if isContextNumber("-") || isContextNumber("-3a") || isContextNumber("3") {
		t.Error("not numbers")
	}
}

func TestTakesNextArg(t *testing.T) {
	for _, a := range []string{"-e", "-ie", "--regexp", "--exclude-dir", "-A"} {
		if !takesNextArg(a) {
			t.Errorf("%s", a)
		}
	}
	for _, a := range []string{"-efoo", "-i", "--regexp=x", "x", "-", "-k", "-ke"} {
		if takesNextArg(a) {
			t.Errorf("%s", a)
		}
	}
}

func TestSplitPatterns(t *testing.T) {
	if got := splitPatterns("a\nb"); !reflect.DeepEqual(got, []string{"a", "b"}) {
		t.Errorf("%q", got)
	}
	if got := splitPatterns(""); !reflect.DeepEqual(got, []string{""}) {
		t.Errorf("empty %q", got)
	}
}

func TestPatternFileLines(t *testing.T) {
	if got := patternFileLines("a\nb\n"); !reflect.DeepEqual(got, []string{"a", "b"}) {
		t.Errorf("%q", got)
	}
	if got := patternFileLines(""); got != nil {
		t.Errorf("empty file %q", got)
	}
	if got := patternFileLines("\n"); !reflect.DeepEqual(got, []string{""}) {
		t.Errorf("one empty line %q", got)
	}
}

func TestReadLine(t *testing.T) {
	long := strings.Repeat("y", 100)
	br := bufio.NewReaderSize(strings.NewReader("a\n"+long+"\nlast"), 16)
	var buf []byte
	for _, want := range []string{"a", long, "last"} {
		line, ok, _ := readLine(br, '\n', &buf)
		if !ok || string(line) != want {
			t.Fatalf("got %q %v want %q", line, ok, want)
		}
	}
	if _, ok, err := readLine(br, '\n', &buf); ok || err == nil {
		t.Errorf("end: ok %v err %v", ok, err)
	}
}

func TestGlobMatchesSuffix(t *testing.T) {
	if !globMatchesSuffix("*.c", "src/a.c") || !globMatchesSuffix("src", "a/src/") || !globMatchesSuffix("a.c", "a.c") {
		t.Error("matches")
	}
	if globMatchesSuffix("*.c", "a.h") || globMatchesSuffix("[", "x") || globMatchesSuffix("rc", "src") {
		t.Error("non-matches")
	}
}

func TestAnyGlobMatches(t *testing.T) {
	if !anyGlobMatches([]string{"*.h", "*.c"}, "d/x.c") {
		t.Error("match")
	}
	if anyGlobMatches(nil, "x") || anyGlobMatches([]string{"*.h"}, "x.c") {
		t.Error("non-match")
	}
}

func TestChildPath(t *testing.T) {
	if childPath("", "a") != "a" || childPath("d/", "a") != "d/a" || childPath("d", "a") != "d/a" {
		t.Error("paths")
	}
	if childPath(".", "a") != "./a" {
		t.Error("explicit dot keeps ./")
	}
}

func TestFsName(t *testing.T) {
	if fsName("") != "." || fsName("d") != "d" {
		t.Error("names")
	}
}

func TestNextRuneStart(t *testing.T) {
	line := []byte("aé")
	if nextRuneStart(line, 0) != 1 || nextRuneStart(line, 1) != 3 {
		t.Error("runes")
	}
	if nextRuneStart(line, 3) != 4 {
		t.Error("past the end")
	}
}

func BenchmarkContextOrDefault(b *testing.B) {
	for b.Loop() {
		contextOrDefault(notGiven, 3)
	}
}

func BenchmarkNormalizeArgs(b *testing.B) {
	args := []string{"-rn", "-5", "--color", "-e", "x", "dir"}
	for b.Loop() {
		normalizeArgs(args)
	}
}

func BenchmarkIsContextNumber(b *testing.B) {
	for b.Loop() {
		isContextNumber("-123")
	}
}

func BenchmarkTakesNextArg(b *testing.B) {
	for b.Loop() {
		takesNextArg("-inve")
	}
}

func BenchmarkSplitPatterns(b *testing.B) {
	for b.Loop() {
		splitPatterns("a\nb\nc")
	}
}

func BenchmarkPatternFileLines(b *testing.B) {
	for b.Loop() {
		patternFileLines("a\nb\nc\n")
	}
}

func BenchmarkReadLine(b *testing.B) {
	text := strings.Repeat("some line of text\n", 64)
	var buf []byte
	for b.Loop() {
		br := bufio.NewReader(strings.NewReader(text))
		for {
			if _, ok, _ := readLine(br, '\n', &buf); !ok {
				break
			}
		}
	}
}

func BenchmarkGlobMatchesSuffix(b *testing.B) {
	for b.Loop() {
		globMatchesSuffix("*.c", "a/b/c/d.c")
	}
}

func BenchmarkAnyGlobMatches(b *testing.B) {
	globs := []string{"*.h", "*.c"}
	for b.Loop() {
		anyGlobMatches(globs, "a/b.c")
	}
}

func BenchmarkChildPath(b *testing.B) {
	for b.Loop() {
		childPath("dir", "name")
	}
}

func BenchmarkFsName(b *testing.B) {
	for b.Loop() {
		fsName("")
	}
}

func BenchmarkNextRuneStart(b *testing.B) {
	line := []byte("aé")
	for b.Loop() {
		nextRuneStart(line, 1)
	}
}
