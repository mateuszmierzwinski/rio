package version

import (
	"strings"
	"testing"
)

func TestVersionOf(t *testing.T) {
	cases := []struct {
		name, series, build, want string
	}{
		{"a stamped build", "1.0", "1761300000", "1.0.1761300000"},
		{"no stamp", "1.0", "", "1.0.0"},
		{"an unsubstituted placeholder", "1.0", "{BUILD_TIMESTAMP}", "1.0.0"},
		{"a stamp that is not a number", "1.0", "today", "1.0.0"},
		{"a stamp with a sign", "1.0", "-5", "1.0.0"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			if got := versionOf(c.series, c.build); got != c.want {
				t.Fatalf("versionOf(%q, %q) = %q, want %q", c.series, c.build, got, c.want)
			}
		})
	}
}

// Whatever the build was, String answers something that reads as a version
// — never a Bazel placeholder, which is what would otherwise be printed by
// a build made without --stamp.
func TestStringIsAlwaysAVersion(t *testing.T) {
	got := String()
	if strings.Contains(got, "{") || strings.Count(got, ".") != 2 {
		t.Fatalf("String() = %q", got)
	}
}

func BenchmarkString(b *testing.B) {
	for b.Loop() {
		_ = String()
	}
}

func BenchmarkVersionOf(b *testing.B) {
	for b.Loop() {
		_ = versionOf("1.0", "1761300000")
	}
}
