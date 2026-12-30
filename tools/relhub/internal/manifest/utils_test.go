// SPDX-License-Identifier: MIT

package manifest

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"strings"
	"testing"
)

var sample = Manifest{
	Name:    "editor",
	Version: "1.1.1798000000",
	Target:  "riscv64",
	SHA256:  strings.Repeat("ab", 32),
	Size:    4096,
}

func testKey(t testing.TB) (ed25519.PublicKey, ed25519.PrivateKey) {
	t.Helper()
	private := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{7}, ed25519.SeedSize))
	return private.Public().(ed25519.PublicKey), private
}

func TestValidName(t *testing.T) {
	for _, good := range []string{"a", "editor", "rio-get", "0ad", strings.Repeat("a", 64)} {
		if !ValidName(good) {
			t.Errorf("%q refused", good)
		}
	}
	bad := []string{"", "-a", "A", "a.b", "a/b", "../a", "/etc", "a\x00", "a b", "a\n", strings.Repeat("a", 65), "ä"}
	for _, name := range bad {
		if ValidName(name) {
			t.Errorf("%q accepted", name)
		}
	}
}

func TestValidVersion(t *testing.T) {
	for _, good := range []string{"0.0.0", "1.1.1798000000", "10.20.30"} {
		if !ValidVersion(good) {
			t.Errorf("%q refused", good)
		}
	}
	bad := []string{"", "1", "1.1", "1.1.1.1", "01.1.1", "1.1.x", "1..1", ".0.10", "1.1.1\n", "../1.1", "-1.1.1",
		"1.1." + strings.Repeat("9", 19), "1.1.1\x00"}
	for _, version := range bad {
		if ValidVersion(version) {
			t.Errorf("%q accepted", version)
		}
	}
}

func TestValidTarget(t *testing.T) {
	for _, good := range []string{"riscv64", "amd64", "x86_64"} {
		if !ValidTarget(good) {
			t.Errorf("%q refused", good)
		}
	}
	for _, bad := range []string{"", "_a", "RISCV64", "a/b", "..", "a-b", strings.Repeat("a", 33), "a\x00"} {
		if ValidTarget(bad) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestValidDigest(t *testing.T) {
	if !ValidDigest(sample.SHA256) {
		t.Fatal("a good digest was refused")
	}
	for _, bad := range []string{"", "ab", strings.Repeat("AB", 32), strings.Repeat("g", 64), strings.Repeat("a", 65)} {
		if ValidDigest(bad) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestValidateAccepts(t *testing.T) {
	if err := Validate(sample); err != nil {
		t.Fatal(err)
	}
}

func TestValidateNamesTheField(t *testing.T) {
	cases := map[error]func(*Manifest){
		ErrName:    func(m *Manifest) { m.Name = "../x" },
		ErrVersion: func(m *Manifest) { m.Version = "1.0" },
		ErrTarget:  func(m *Manifest) { m.Target = "/" },
		ErrDigest:  func(m *Manifest) { m.SHA256 = "zz" },
		ErrSize:    func(m *Manifest) { m.Size = -1 },
	}
	for want, spoil := range cases {
		m := sample
		spoil(&m)
		if err := Validate(m); !errors.Is(err, want) {
			t.Errorf("want %v, got %v", want, err)
		}
	}
}

func TestCanonicalIsStable(t *testing.T) {
	if !bytes.Equal(Canonical(sample), Canonical(sample)) {
		t.Fatal("two encodings of one manifest differ")
	}
	if !bytes.HasPrefix(Canonical(sample), []byte(magic)) {
		t.Fatal("the magic is missing")
	}
}

// Every field is signed: changing one byte of any of them changes the bytes.
func TestCanonicalCoversEveryField(t *testing.T) {
	changes := []func(*Manifest){
		func(m *Manifest) { m.Name = "editos" },
		func(m *Manifest) { m.Version = "1.1.1798000001" },
		func(m *Manifest) { m.Target = "riscv65" },
		func(m *Manifest) { m.SHA256 = strings.Repeat("ab", 31) + "ac" },
		func(m *Manifest) { m.Size++ },
	}
	for i, change := range changes {
		m := sample
		change(&m)
		if bytes.Equal(Canonical(m), Canonical(sample)) {
			t.Errorf("change %d did not change the signed bytes", i)
		}
	}
}

// Fields that concatenate to the same text must not encode to the same
// bytes: without lengths, "a"+"1.0.10" and "a1"+".0.10" would collide.
func TestCanonicalIsUnambiguous(t *testing.T) {
	pairs := [][2]Manifest{
		{{Name: "a", Version: "1.0.10"}, {Name: "a1", Version: ".0.10"}},
		{{Version: "1.0.1", Target: "0riscv"}, {Version: "1.0.10", Target: "riscv"}},
		{{Target: "ab", SHA256: "cd"}, {Target: "abc", SHA256: "d"}},
		{{Name: "a\x00\x00\x00\x01b"}, {Name: "a", Version: "b"}},
		{{Name: "ab"}, {Name: "a", Version: "b"}},
	}
	for i, pair := range pairs {
		if bytes.Equal(Canonical(pair[0]), Canonical(pair[1])) {
			t.Errorf("pair %d collides", i)
		}
	}
}

func TestSignVerify(t *testing.T) {
	public, private := testKey(t)
	if !Verify(public, sample, Sign(private, sample)) {
		t.Fatal("a good signature was refused")
	}
}

func TestVerifyRefuses(t *testing.T) {
	public, private := testKey(t)
	signature := Sign(private, sample)
	other := sample
	other.Name = "shell"
	stranger := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{9}, ed25519.SeedSize)).Public().(ed25519.PublicKey)
	switch {
	case Verify(public, other, signature):
		t.Fatal("a signature for another manifest was accepted")
	case Verify(stranger, sample, signature):
		t.Fatal("another key's signature was accepted")
	case Verify(public, sample, signature[:10]), Verify(public[:5], sample, signature), Verify(nil, sample, nil):
		t.Fatal("a malformed key or signature was accepted")
	}
}

func TestCompare(t *testing.T) {
	cases := []struct {
		a, b string
		want int
	}{
		{"1.0.9", "1.0.10", -1}, {"1.2.0", "1.10.0", -1}, {"2.0.0", "1.99.99", 1},
		{"1.1.5", "1.1.5", 0}, {"1.1.1798000001", "1.1.1798000000", 1},
	}
	for _, c := range cases {
		if got, err := Compare(c.a, c.b); err != nil || got != c.want {
			t.Errorf("Compare(%s, %s) = %d, %v; want %d", c.a, c.b, got, err, c.want)
		}
	}
}

func TestCompareRefusesMalformed(t *testing.T) {
	for _, pair := range [][2]string{{"1.0", "1.0.0"}, {"1.0.0", "x"}, {"", ""}} {
		if _, err := Compare(pair[0], pair[1]); !errors.Is(err, ErrVersion) {
			t.Errorf("%v: got %v", pair, err)
		}
	}
}

func TestCheckPayload(t *testing.T) {
	body := []byte("the artifact")
	sum := sha256.Sum256(body)
	m := Manifest{SHA256: hex.EncodeToString(sum[:]), Size: int64(len(body))}
	if err := CheckPayload(m, int64(len(body)), sum[:]); err != nil {
		t.Fatal(err)
	}
	if err := CheckPayload(m, int64(len(body))+1, sum[:]); !errors.Is(err, ErrSizeMismatch) {
		t.Fatalf("size: got %v", err)
	}
	wrong := sha256.Sum256([]byte("another artifact"))
	if err := CheckPayload(m, int64(len(body)), wrong[:]); !errors.Is(err, ErrDigestMismatch) {
		t.Fatalf("digest: got %v", err)
	}
}

func BenchmarkValidName(b *testing.B) {
	for b.Loop() {
		ValidName(sample.Name)
	}
}

func BenchmarkValidVersion(b *testing.B) {
	for b.Loop() {
		ValidVersion(sample.Version)
	}
}

func BenchmarkValidTarget(b *testing.B) {
	for b.Loop() {
		ValidTarget(sample.Target)
	}
}

func BenchmarkValidDigest(b *testing.B) {
	for b.Loop() {
		ValidDigest(sample.SHA256)
	}
}

func BenchmarkValidate(b *testing.B) {
	for b.Loop() {
		_ = Validate(sample)
	}
}

func BenchmarkCanonical(b *testing.B) {
	for b.Loop() {
		Canonical(sample)
	}
}

func BenchmarkSign(b *testing.B) {
	_, private := testKey(b)
	for b.Loop() {
		Sign(private, sample)
	}
}

func BenchmarkVerify(b *testing.B) {
	public, private := testKey(b)
	signature := Sign(private, sample)
	for b.Loop() {
		Verify(public, sample, signature)
	}
}

func BenchmarkCompare(b *testing.B) {
	for b.Loop() {
		_, _ = Compare("1.1.1798000000", "1.1.1798000001")
	}
}

func BenchmarkCheckPayload(b *testing.B) {
	sum := sha256.Sum256(nil)
	m := Manifest{SHA256: hex.EncodeToString(sum[:])}
	for b.Loop() {
		_ = CheckPayload(m, 0, sum[:])
	}
}

func BenchmarkParts(b *testing.B) {
	for b.Loop() {
		_, _ = parts(sample.Version)
	}
}
