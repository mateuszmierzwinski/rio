package lineedit

import "testing"

func TestCommonPrefix(t *testing.T) {
	cases := []struct {
		in   []string
		want string
	}{
		{nil, ""}, {[]string{"abc"}, "abc"}, {[]string{"abc", "abd", "ab"}, "ab"},
		{[]string{"x", "y"}, ""}, {[]string{"żółw", "żółty"}, "żół"},
	}
	for _, c := range cases {
		if got := commonPrefix(c.in); got != c.want {
			t.Errorf("commonPrefix(%q) = %q, want %q", c.in, got, c.want)
		}
	}
}

func TestLastLine(t *testing.T) {
	if lastLine("a\nb\n$ ") != "$ " || lastLine("$ ") != "$ " || lastLine("") != "" {
		t.Fatal("lastLine")
	}
}

func TestDisplayName(t *testing.T) {
	cases := map[string]string{"src/go/": "go/", "a/b": "b", "plain": "plain", "dir/": "dir/", "/": "/"}
	for in, want := range cases {
		if got := displayName(in); got != want {
			t.Errorf("displayName(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestListingFillsRowsAcrossTheWidth(t *testing.T) {
	got := listing([]string{"aa", "bbbb", "c"}, 12)
	if got != "aa    bbbb\nc\n" {
		t.Fatalf("%q", got)
	}
	if got := listing([]string{"longname"}, 3); got != "longname\n" {
		t.Fatalf("narrow: %q", got)
	}
}

func BenchmarkCommonPrefix(b *testing.B) {
	words := []string{"xfscheck", "xfsload", "xfsrepair"}
	for b.Loop() {
		commonPrefix(words)
	}
}

func BenchmarkLastLine(b *testing.B) {
	for b.Loop() {
		lastLine("host\n/root # ")
	}
}

func BenchmarkDisplayName(b *testing.B) {
	for b.Loop() {
		displayName("userland/quokkaos/")
	}
}

func BenchmarkListing(b *testing.B) {
	cands := []string{"init", "rc", "sh", "sshd", "statsd", "top", "uptime", "xfscheck"}
	for b.Loop() {
		listing(cands, 80)
	}
}
