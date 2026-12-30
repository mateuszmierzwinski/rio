package btbond

import (
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

func aBond() smp.Bond {
	b := smp.Bond{EDIV: 0x1234, Rand: [8]byte{1, 2, 3, 4, 5, 6, 7, 8}, KeySize: 16, HasLongTermKey: true, HasIdentity: true}
	for i := range b.LongTermKey {
		b.LongTermKey[i], b.IdentityKey[i] = byte(0xa0+i), byte(0xb0+i)
	}
	b.Identity = smp.Party{Address: [6]byte{6, 5, 4, 3, 2, 1}, AddressKind: 1}
	return b
}

func TestThereAndBack(t *testing.T) {
	b := aBond()
	text := Encode(b)
	if got, err := Decode(text); err != nil || got != b {
		t.Errorf("%+v, %v\n%s", got, err, text)
	}
	b.HasIdentity, b.IdentityKey, b.Identity = false, smp.Key{}, smp.Party{}
	if got, err := Decode(Encode(b)); err != nil || got != b {
		t.Errorf("without an identity: %+v, %v", got, err)
	}
	if !strings.HasPrefix(text, "ltk=a0a1a2") || strings.Count(text, "\n") != 6 {
		t.Errorf("the text: %q", text)
	}
}

func TestField(t *testing.T) {
	fields := map[string]string{"a": "0102", "b": "zz", "c": "01"}
	if raw, ok := field(fields, "a", 2); !ok || raw[1] != 2 {
		t.Errorf("% x %v", raw, ok)
	}
	for _, name := range []string{"b", "c", "missing"} {
		if _, ok := field(fields, name, 2); ok {
			t.Errorf("%s was taken", name)
		}
	}
}

func TestLines(t *testing.T) {
	if fields, ok := lines("a=1\nb=2\n"); !ok || fields["a"] != "1" || fields["b"] != "2" {
		t.Errorf("%v %v", fields, ok)
	}
	for name, bad := range map[string]string{"no equals": "a=1\nnonsense\n", "twice": "a=1\na=2\n", "no name": "=1\n", "too long": strings.Repeat("a=1\n", 400)} {
		if _, ok := lines(bad); ok {
			t.Errorf("%s was taken", name)
		}
	}
}

func TestDecodeWhatIsNotABond(t *testing.T) {
	good := Encode(aBond())
	for name, bad := range map[string]string{
		"empty":                "",
		"no key":               strings.Replace(good, "ltk=", "xtk=", 1),
		"a short key":          strings.Replace(good, "ltk=a0", "ltk=", 1),
		"a key of 56 bits":     strings.Replace(good, "size=10", "size=07", 1),
		"a key that is no hex": strings.Replace(good, "ltk=a0", "ltk=zz", 1),
		"half an identity":     strings.Replace(good, "identity=01", "identity=", 1),
		"an address kind of 9": strings.Replace(good, "identity=01", "identity=09", 1),
		"a line twice":         good + "ediv=0000\n",
	} {
		if _, err := Decode(bad); !errors.Is(err, ErrNotABond) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func BenchmarkEncode(b *testing.B) {
	bond := aBond()
	for b.Loop() {
		_ = Encode(bond)
	}
}

func BenchmarkField(b *testing.B) {
	fields := map[string]string{"a": "0102"}
	for b.Loop() {
		_, _ = field(fields, "a", 2)
	}
}

func BenchmarkLines(b *testing.B) {
	text := Encode(aBond())
	for b.Loop() {
		_, _ = lines(text)
	}
}

func BenchmarkDecode(b *testing.B) {
	text := Encode(aBond())
	for b.Loop() {
		_, _ = Decode(text)
	}
}
