package codec

import (
	"strconv"
	"strings"
)

// The widest value of each integer kind, indexed by its size in bytes.
var (
	signedDigits   = [9]int{1: 4, 2: 6, 4: 11, 8: 20}
	unsignedDigits = [9]int{1: 3, 2: 5, 4: 10, 8: 20}
	octalDigits    = [9]int{1: 3, 2: 6, 4: 11, 8: 22}
	hexDigits      = [9]int{1: 2, 2: 4, 4: 8, 8: 16}
)

// namedChars is -t a's names for the control characters and space.
var namedChars = [33]string{"nul", "soh", "stx", "etx", "eot", "enq", "ack", "bel", "bs", "ht", "nl", "vt",
	"ff", "cr", "so", "si", "dle", "dc1", "dc2", "dc3", "dc4", "nak", "syn", "etb", "can", "em", "sub", "esc",
	"fs", "gs", "rs", "us", "sp"}

// charEscapes is -t c's backslash escapes.
var charEscapes = map[byte]string{0: `\0`, '\a': `\a`, '\b': `\b`, '\f': `\f`, '\n': `\n`, '\r': `\r`,
	'\t': `\t`, '\v': `\v`}

// odKinds is every -t letter's kind.
var odKinds = map[byte]fieldKind{
	'a': namedCharKind{}, 'c': charKind{},
	'd': signedKind{}, 'u': unsignedKind{}, 'o': octalKind{}, 'x': hexKind{},
}

// sizeLetters is the C type names -t takes in place of a byte count.
var sizeLetters = map[byte]int{'C': 1, 'S': 2, 'I': 4, 'L': 8}

// defaultTypeSize is an integer type's size when -t gives none (an int).
const defaultTypeSize = 4

// namedCharKind is -t a: each byte's ASCII name (the high bit dropped).
type namedCharKind struct{}

// Sized is false: a takes no size.
func (namedCharKind) Sized() bool { return false }

// Width is three: "nul".
func (namedCharKind) Width(int) int { return 3 }

// Render is the byte's name, or the character itself.
func (namedCharKind) Render(v uint64, _ int) string {
	c := byte(v) & 0x7f // #nosec G115 -- v holds one byte (a and c take no size); truncation is intended
	switch {
	case int(c) < len(namedChars):
		return namedChars[c]
	case c == 0x7f:
		return "del"
	}
	return string(rune(c))
}

// charKind is -t c: printable bytes as themselves, C escapes, octal.
type charKind struct{}

// Sized is false: c takes no size.
func (charKind) Sized() bool { return false }

// Width is three: "001".
func (charKind) Width(int) int { return 3 }

// Render is the byte as a character, an escape or three octal digits.
func (charKind) Render(v uint64, _ int) string {
	c := byte(v) // #nosec G115 -- v holds one byte (a and c take no size); truncation is intended
	if esc, ok := charEscapes[c]; ok {
		return esc
	}
	if c >= ' ' && c <= '~' {
		return string(rune(c))
	}
	return zeroPad(strconv.FormatUint(uint64(c), 8), 3)
}

// signedKind is -t d: signed decimal.
type signedKind struct{}

// Sized is true.
func (signedKind) Sized() bool { return true }

// Width is the widest negative number of the size.
func (signedKind) Width(size int) int { return signedDigits[size] }

// Render is the value as a signed number of size bytes.
func (signedKind) Render(v uint64, size int) string {
	return strconv.FormatInt(signExtend(v, size), 10)
}

// unsignedKind is -t u: unsigned decimal.
type unsignedKind struct{}

// Sized is true.
func (unsignedKind) Sized() bool { return true }

// Width is the largest number of the size.
func (unsignedKind) Width(size int) int { return unsignedDigits[size] }

// Render is the value in decimal.
func (unsignedKind) Render(v uint64, _ int) string { return strconv.FormatUint(v, 10) }

// octalKind is -t o: octal, zero-padded to the size's full width.
type octalKind struct{}

// Sized is true.
func (octalKind) Sized() bool { return true }

// Width is the octal digits of the size.
func (octalKind) Width(size int) int { return octalDigits[size] }

// Render is the value in octal.
func (octalKind) Render(v uint64, size int) string {
	return zeroPad(strconv.FormatUint(v, 8), octalDigits[size])
}

// hexKind is -t x: hexadecimal, zero-padded to the size's full width.
type hexKind struct{}

// Sized is true.
func (hexKind) Sized() bool { return true }

// Width is the hex digits of the size.
func (hexKind) Width(size int) int { return hexDigits[size] }

// Render is the value in lower-case hex.
func (hexKind) Render(v uint64, size int) string {
	return zeroPad(strconv.FormatUint(v, 16), hexDigits[size])
}

// parseTypes reads one -t argument, which may hold several types ("x1z",
// "ax1", "d2u4").
func parseTypes(spec string) ([]odSpec, error) {
	if spec == "" {
		return nil, newArgumentError("invalid type string '%s'", spec)
	}
	var out []odSpec
	for rest := spec; rest != ""; {
		s, next, err := parseOneType(rest, spec)
		if err != nil {
			return nil, err
		}
		out, rest = append(out, s), next
	}
	return out, nil
}

// parseOneType reads the type at the start of s (whole is the argument,
// for the message) and returns the rest.
func parseOneType(s, whole string) (odSpec, string, error) {
	kind, ok := odKinds[s[0]]
	if !ok {
		return odSpec{}, "", badTypeChar(s[0], whole)
	}
	size, rest := 1, s[1:]
	if kind.Sized() {
		var err error
		if size, rest, err = parseTypeSize(rest, whole); err != nil {
			return odSpec{}, "", err
		}
	}
	spec := odSpec{kind: kind, size: size, width: kind.Width(size)}
	if strings.HasPrefix(rest, "z") {
		spec.trailer, rest = true, rest[1:]
	}
	return spec, rest, nil
}

// parseTypeSize reads an integer type's size: a byte count, a C type
// letter or nothing (an int's four bytes).
func parseTypeSize(s, whole string) (int, string, error) {
	if s != "" {
		if n, ok := sizeLetters[s[0]]; ok {
			return n, s[1:], nil
		}
	}
	digits := s[:len(s)-len(strings.TrimLeft(s, "0123456789"))]
	if digits == "" {
		return defaultTypeSize, s, nil
	}
	n, err := strconv.Atoi(digits)
	if err != nil || n > 8 || hexDigits[n] == 0 {
		return 0, "", badTypeSize(whole, n)
	}
	return n, s[len(digits):], nil
}
