package accounts

import (
	"strings"
	"testing"
)

func TestValidName(t *testing.T) {
	for _, ok := range []string{"a", "bob", "a.b-c_9", strings.Repeat("a", 32)} {
		if !ValidName(ok) {
			t.Errorf("%q refused", ok)
		}
	}
	for _, bad := range []string{"", "Bob", "9a", "_a", "a b", "a\x00", strings.Repeat("a", 33), "ż"} {
		if ValidName(bad) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestValidPassword(t *testing.T) {
	if ValidPassword("1234567") || !ValidPassword("12345678") || ValidPassword(strings.Repeat("x", 73)) {
		t.Fatal("ValidPassword")
	}
}

func TestRandomString(t *testing.T) {
	a, err := RandomString(accessKeyAlphabet, accessKeyLen)
	if err != nil || len(a) != accessKeyLen || strings.Trim(a, accessKeyAlphabet) != "" {
		t.Fatalf("%q %v", a, err)
	}
	b, _ := RandomString(accessKeyAlphabet, accessKeyLen)
	if a == b {
		t.Fatal("not random")
	}
	if s, _ := RandomString("x", 0); s != "" {
		t.Fatal("zero length")
	}
}

func TestNameByte(t *testing.T) {
	if !nameByte('-') || nameByte('/') {
		t.Fatal("nameByte")
	}
}

func BenchmarkValidName(b *testing.B) {
	for b.Loop() {
		_ = ValidName("some.user-name_1")
	}
}

func BenchmarkNameByte(b *testing.B) {
	for b.Loop() {
		_ = nameByte('q')
	}
}

func BenchmarkValidPassword(b *testing.B) {
	for b.Loop() {
		_ = ValidPassword("correct horse battery")
	}
}

func BenchmarkRandomString(b *testing.B) {
	for b.Loop() {
		_, _ = RandomString(secretAlphabet, secretLen)
	}
}
