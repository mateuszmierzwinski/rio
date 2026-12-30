// SPDX-License-Identifier: MIT

package version

import (
	"strings"
	"testing"
)

func TestVersionOfStamped(t *testing.T) {
	if got := versionOf("1.1", "1798000000"); got != "1.1.1798000000" {
		t.Fatalf("got %q", got)
	}
}

func TestVersionOfUnstamped(t *testing.T) {
	for _, build := range []string{"", "{BUILD_TIMESTAMP}", "12x"} {
		if got := versionOf("1.1", build); got != "1.1.0" {
			t.Fatalf("build %q: got %q", build, got)
		}
	}
}

func TestStringHasThreeParts(t *testing.T) {
	if strings.Count(String(), ".") != 2 {
		t.Fatalf("got %q", String())
	}
}

func BenchmarkVersionOf(b *testing.B) {
	for b.Loop() {
		versionOf("1.1", "1798000000")
	}
}
