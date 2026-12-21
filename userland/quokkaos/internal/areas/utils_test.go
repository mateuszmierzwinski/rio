package areas

import "testing"

func TestIsBlank(t *testing.T) {
	for _, s := range []string{"", "   ", "# x", "  # x"} {
		if !isBlank(s) {
			t.Errorf("%q not blank", s)
		}
	}
	for _, s := range []string{"area a", " drop a", "x # y"} {
		if isBlank(s) {
			t.Errorf("%q blank", s)
		}
	}
}

func TestMemberPath(t *testing.T) {
	cases := []struct {
		word, path     string
		byPath, hashed bool
	}{
		{"rw=/a", "/a", false, false},
		{"ro=/a!bypath", "/a", true, false},
		{"rw=/a@sha256:00", "/a", false, true},
		{"rw=", "", false, false},
	}
	for _, c := range cases {
		p, b, h := memberPath(c.word)
		if p != c.path || b != c.byPath || h != c.hashed {
			t.Errorf("%q: %q %v %v", c.word, p, b, h)
		}
	}
	if isMember("rx=/a") || isMember("size=1") || !isMember("ro=/a") {
		t.Error("isMember")
	}
}

func TestEntryKind(t *testing.T) {
	if entryKind([]string{"area", "a"}) != "area" || entryKind([]string{"drop", "a"}) != "drop" {
		t.Error("known kinds")
	}
	if entryKind([]string{"area"}) != "" || entryKind([]string{"areas", "a"}) != "" || entryKind(nil) != "" {
		t.Error("unknown kinds")
	}
}

func BenchmarkMemberPath(b *testing.B) {
	for b.Loop() {
		memberPath("rw=/usr/sbin/soundd!bypath")
	}
}

func BenchmarkWithHash(b *testing.B) {
	var sum [32]byte
	for b.Loop() {
		withHash("rw=/usr/sbin/soundd", sum)
	}
}

func BenchmarkIsBlank(b *testing.B) {
	for b.Loop() {
		isBlank("  # a comment")
	}
}

func BenchmarkEntryKind(b *testing.B) {
	w := []string{"area", "a", "size=1"}
	for b.Loop() {
		entryKind(w)
	}
}
