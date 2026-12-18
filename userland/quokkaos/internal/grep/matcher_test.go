package grep

import (
	"reflect"
	"testing"
)

// mustMatcher compiles patterns under o or fails the test.
func mustMatcher(t *testing.T, o *options, patterns ...string) lineMatcher {
	t.Helper()
	m, err := newMatcher(patterns, o)
	if err != nil {
		t.Fatal(err)
	}
	return m
}

func TestWordMatching(t *testing.T) {
	m := mustMatcher(t, &options{wordRegexp: true}, "foo")
	for line, want := range map[string]bool{"foo": true, "a foo b": true, "foobar": false, "barfoo foo": true,
		"_foo": false, "foo_": false, "(foo)": true, "": false} {
		if m.matches([]byte(line)) != want {
			t.Errorf("%q: want %v", line, want)
		}
	}
}

func TestWordMatchingRetriesShorter(t *testing.T) {
	m := mustMatcher(t, &options{mode: modeExtended, wordRegexp: true}, "foo[a-z ]*")
	if got := m.spans([]byte("foo barX")); !reflect.DeepEqual(got, [][2]int{{0, 3}}) {
		t.Errorf("got %v", got)
	}
	m = mustMatcher(t, &options{wordRegexp: true}, "ab")
	if got := m.spans([]byte("ab ab xab ab")); !reflect.DeepEqual(got, [][2]int{{0, 2}, {3, 5}, {10, 12}}) {
		t.Errorf("got %v", got)
	}
}

func TestWordMatchingKeepsAnchors(t *testing.T) {
	m := mustMatcher(t, &options{wordRegexp: true}, "^ab")
	if got := m.spans([]byte("ab ab")); !reflect.DeepEqual(got, [][2]int{{0, 2}}) {
		t.Errorf("got %v", got)
	}
	if m.matches([]byte("x ab")) {
		t.Error("^ matched mid-line")
	}
}

func TestLineRegexpWinsOverWord(t *testing.T) {
	m := mustMatcher(t, &options{wordRegexp: true, lineRegexp: true}, "a b")
	if !m.matches([]byte("a b")) || m.matches([]byte("a b c")) {
		t.Error("-x")
	}
}

func TestLongestMatch(t *testing.T) {
	m := mustMatcher(t, &options{mode: modeExtended}, "a|ab")
	if got := m.spans([]byte("abc")); !reflect.DeepEqual(got, [][2]int{{0, 2}}) {
		t.Errorf("leftmost-longest: %v", got)
	}
}

func TestIgnoreCaseFixed(t *testing.T) {
	m := mustMatcher(t, &options{mode: modeFixed, ignoreCase: true}, "A.B")
	if !m.matches([]byte("xa.by")) || m.matches([]byte("aXb")) {
		t.Error("-iF")
	}
}

func TestNoPatterns(t *testing.T) {
	m := mustMatcher(t, &options{})
	if m.matches([]byte("x")) || m.spans([]byte("x")) != nil {
		t.Error("no patterns matched")
	}
}

func TestBadPatterns(t *testing.T) {
	for _, p := range []string{`\(a\)\1`, "a[", `a\`, `\(a`} {
		if _, err := newMatcher([]string{p}, &options{}); err == nil {
			t.Errorf("%q accepted", p)
		}
	}
	if _, err := newMatcher([]string{"(a"}, &options{mode: modeExtended}); err == nil {
		t.Error("ERE (a accepted")
	}
}

func BenchmarkWordSpans(b *testing.B) {
	m, _ := newMatcher([]string{"ab"}, &options{wordRegexp: true})
	line := []byte("ab ab xab ab abab ab")
	for b.Loop() {
		m.spans(line)
	}
}
