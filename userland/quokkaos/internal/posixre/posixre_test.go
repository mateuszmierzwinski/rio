package posixre

import (
	"errors"
	"testing"
)

func TestBRE(t *testing.T) {
	cases := []struct {
		pattern, line string
		match         bool
	}{
		{`a\(b\)*c`, "abbc", true},
		{`a(b)c`, "a(b)c", true},
		{`a\{2\}`, "aa", true},
		{`a{2}`, "a{2}", true},
		{`^*x`, "*x", true},
		{`a\|b`, "b", true},
		{`a|b`, "a|b", true},
		{`x+`, "x+", true},
		{`x\+`, "xxx", true},
		{`[[:digit:]]\{3\}`, "ab123", true},
		{`[]a]`, "]", true},
		{`[a\]`, `\`, true},
		{`a^b`, "a^b", true},
		{`a$b`, "a$b", true},
		{`\<the\>`, "other", false},
		{`\<the\>`, "in the end", true},
		{`a.c`, "abc", true},
		{`^abc$`, "abc", true},
	}
	for _, c := range cases {
		re, err := Compile(c.pattern, Options{})
		if err != nil {
			t.Errorf("%q: %v", c.pattern, err)
			continue
		}
		if re.MatchString(c.line) != c.match {
			t.Errorf("%q on %q: want %v", c.pattern, c.line, c.match)
		}
	}
}

func TestERE(t *testing.T) {
	cases := []struct {
		pattern, line string
		match         bool
	}{
		{`a(b|c)+d`, "abcbd", true},
		{`x{2,3}`, "xx", true},
		{`a\(b`, "a(b", true},
		{`colou?r`, "color", true},
		{`^(foo|bar)$`, "bar", true},
	}
	for _, c := range cases {
		re, err := Compile(c.pattern, Options{Extended: true})
		if err != nil || re.MatchString(c.line) != c.match {
			t.Errorf("%q on %q: %v", c.pattern, c.line, err)
		}
	}
}

func TestLiteralAndCase(t *testing.T) {
	re, _ := Compile("a.b*", Options{Literal: true})
	if !re.MatchString("xa.b*y") || re.MatchString("axbb") {
		t.Error("literal")
	}
	re, _ = Compile("hello", Options{IgnoreCase: true})
	if !re.MatchString("HeLLo") {
		t.Error("ignore case")
	}
}

func TestRefusals(t *testing.T) {
	for pattern, want := range map[string]error{`\(a\)\1`: ErrBackReference, `[abc`: ErrUnterminated, `ab\`: ErrTrailingBackslash, `a\{1`: ErrUnmatchedBrace} {
		if _, err := Compile(pattern, Options{}); !errors.Is(err, want) {
			t.Errorf("%q: %v", pattern, err)
		}
	}
}

func TestBracketEnd(t *testing.T) {
	for s, want := range map[string]int{"[abc]": 4, "[]a]": 3, "[^]a]": 4, "[[:alpha:]x]": 11, "[ab": -1} {
		if got := bracketEnd(s, 0); got != want {
			t.Errorf("%q: %d, want %d", s, got, want)
		}
	}
}

func BenchmarkTranslate(b *testing.B) {
	for b.Loop() {
		_, _ = Translate(`^\([a-z]*\)[[:space:]]\{2,\}x\+$`, Options{})
	}
}

func BenchmarkBracketEnd(b *testing.B) {
	for b.Loop() {
		bracketEnd("[[:alpha:]_-]", 0)
	}
}
