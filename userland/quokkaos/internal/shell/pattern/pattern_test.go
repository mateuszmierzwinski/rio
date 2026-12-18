package pattern

import (
	"strings"
	"testing"
)

func TestMatch(t *testing.T) {
	cases := []struct {
		pat, name string
		want      bool
	}{
		{"", "", true}, {"", "a", false}, {"*", "", true}, {"*", "anything", true},
		{"a*b", "ab", true}, {"a*b", "axxb", true}, {"a*b", "axxbc", false},
		{"?", "a", true}, {"?", "", false}, {"a?c", "abc", true},
		{"*.tar.gz", "x.tar.gz", true}, {"*.*", "noext", false},
		{"[abc]", "b", true}, {"[abc]", "d", false}, {"[!abc]", "d", true}, {"[^abc]", "a", false},
		{"[a-c]x", "bx", true}, {"[a-c]x", "dx", false}, {"[]]", "]", true}, {"[!]]", "a", true},
		{"[[:digit:]]*", "9lives", true}, {"[[:alpha:]]", "1", false}, {"[[:space:]]", "\t", true},
		{"[[:upper:][:digit:]]", "Q", true}, {"[[:nope:]]", "n", false},
		{`\*`, "*", true}, {`\*`, "a", false}, {`a\`, `a\`, true}, {"[a", "[a", true}, {"[a", "a", false},
		{`[\]]`, "]", true}, {"*a*a*a*a*b", strings.Repeat("a", 40), false},
		{"--*", "--help", true}, {"-[hv]", "-v", true},
	}
	for _, c := range cases {
		if got := Match(c.pat, c.name); got != c.want {
			t.Errorf("Match(%q, %q) = %v, want %v", c.pat, c.name, got, c.want)
		}
	}
}

func TestHasMeta(t *testing.T) {
	for pat, want := range map[string]bool{"abc": false, "a*": true, `a\*`: false, "a?": true, "[x]": true, `\[`: false, "": false} {
		if got := HasMeta(pat); got != want {
			t.Errorf("HasMeta(%q) = %v", pat, got)
		}
	}
}

func TestEscapeRoundTrips(t *testing.T) {
	for _, s := range []string{"plain", "a*b?c[d]e\\f", "", `\`} {
		if !Match(Escape(s), s) {
			t.Errorf("Escape(%q) does not match itself", s)
		}
		if Unescape(Escape(s)) != s {
			t.Errorf("Unescape(Escape(%q)) = %q", s, Unescape(Escape(s)))
		}
		if s != "" && Match(Escape(s), s+"x") {
			t.Errorf("Escape(%q) matches more than itself", s)
		}
	}
	if Unescape(`a\`) != `a\` {
		t.Error("a trailing backslash is kept")
	}
}

func FuzzMatch(f *testing.F) {
	f.Add("*a[!b-d]?\\*", "xaE?*")
	f.Fuzz(func(t *testing.T, pat, name string) {
		Match(pat, name)
		if !Match(Escape(name), name) {
			t.Fatalf("Escape(%q) does not match itself", name)
		}
	})
}

func BenchmarkMatch(b *testing.B) {
	name := strings.Repeat("a", 200)
	for b.Loop() {
		Match("*a*a*a*a*b", name)
	}
}

func BenchmarkHasMeta(b *testing.B) {
	for b.Loop() {
		HasMeta(`/etc/init.d/net\.*`)
	}
}

func BenchmarkEscape(b *testing.B) {
	for b.Loop() {
		Escape("a*b?c[d]")
	}
}

func BenchmarkUnescape(b *testing.B) {
	for b.Loop() {
		Unescape(`a\*b\?c`)
	}
}
