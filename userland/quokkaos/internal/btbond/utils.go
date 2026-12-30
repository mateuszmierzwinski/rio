package btbond

import (
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// Encode is the bond as the text that is kept.
func Encode(b smp.Bond) string {
	var out strings.Builder
	ediv := binary.LittleEndian.AppendUint16(nil, b.EDIV)
	fmt.Fprintf(&out, "ltk=%s\nediv=%s\nrand=%s\nsize=%02x\n", hex.EncodeToString(b.LongTermKey[:]), hex.EncodeToString(ediv),
		hex.EncodeToString(b.Rand[:]), b.KeySize)
	if b.HasIdentity {
		fmt.Fprintf(&out, "irk=%s\nidentity=%02x%s\n", hex.EncodeToString(b.IdentityKey[:]), b.Identity.AddressKind,
			hex.EncodeToString(b.Identity.Address[:]))
	}
	return out.String()
}

// field reads one `name=hex` line's value when it is exactly `want` bytes.
func field(fields map[string]string, name string, want int) ([]byte, bool) {
	raw, err := hex.DecodeString(fields[name])
	return raw, err == nil && len(raw) == want
}

// lines splits the text into its `name=value` lines; false when a line is
// not one, a name comes twice, or the text is longer than a bond file is.
func lines(text string) (map[string]string, bool) {
	fields := map[string]string{}
	if len(text) > MaxFile {
		return nil, false
	}
	for _, line := range strings.Split(strings.TrimSuffix(text, "\n"), "\n") {
		name, value, ok := strings.Cut(line, "=")
		if _, twice := fields[name]; !ok || twice || name == "" {
			return nil, false
		}
		fields[name] = value
	}
	return fields, true
}

// Decode reads kept text back into a bond. The long-term key and its name
// must be there, whole; the identity is optional but whole when present.
func Decode(text string) (smp.Bond, error) {
	var b smp.Bond
	fields, ok := lines(text)
	ltk, ok1 := field(fields, "ltk", smp.KeyBytes)
	ediv, ok2 := field(fields, "ediv", 2)
	random, ok3 := field(fields, "rand", 8)
	size, ok4 := field(fields, "size", 1)
	if !ok || !ok1 || !ok2 || !ok3 || !ok4 || size[0] != smp.KeyBytes {
		return smp.Bond{}, ErrNotABond
	}
	copy(b.LongTermKey[:], ltk)
	copy(b.Rand[:], random)
	b.EDIV, b.KeySize, b.HasLongTermKey = binary.LittleEndian.Uint16(ediv), size[0], true
	if _, has := fields["irk"]; !has {
		return b, nil
	}
	irk, ok5 := field(fields, "irk", smp.KeyBytes)
	identity, ok6 := field(fields, "identity", 7)
	if !ok5 || !ok6 || identity[0] > 1 {
		return smp.Bond{}, ErrNotABond
	}
	copy(b.IdentityKey[:], irk)
	b.Identity.AddressKind, b.HasIdentity = identity[0], true
	copy(b.Identity.Address[:], identity[1:])
	return b, nil
}
