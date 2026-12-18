package codec

import (
	"math/bits"
	"strconv"
	"strings"
)

// sizeSuffixes are the multipliers od's -j and -N accept, GNU's set: b is
// a 512-byte block, a bare or i-suffixed letter a power of 1024, a B one a
// power of 1000.
var sizeSuffixes = map[string]uint64{
	"": 1, "b": 512,
	"k": 1 << 10, "K": 1 << 10, "KiB": 1 << 10, "kB": 1000, "KB": 1000,
	"M": 1 << 20, "MiB": 1 << 20, "MB": 1000 * 1000,
	"G": 1 << 30, "GiB": 1 << 30, "GB": 1000 * 1000 * 1000,
	"T": 1 << 40, "TiB": 1 << 40, "TB": 1000 * 1000 * 1000 * 1000,
}

// nameEscapes are the characters a checksum line's name escapes, GNU's.
var nameEscapes = strings.NewReplacer("\\", "\\\\", "\n", "\\n", "\r", "\\r")

// escapeName is a file name as a checksum line carries it: a backslash,
// newline or carriage return escaped, and true when anything was (the line
// then starts with a backslash, as GNU marks it).
func escapeName(name string) (string, bool) {
	if !strings.ContainsAny(name, "\\\n\r") {
		return name, false
	}
	return nameEscapes.Replace(name), true
}

// unescapeName undoes escapeName; any escape other than \\, \n and \r is
// refused, as GNU refuses the line.
func unescapeName(s string) (string, error) {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' {
			b.WriteByte(s[i])
			continue
		}
		if i++; i == len(s) {
			return "", errBadEscape
		}
		switch s[i] {
		case '\\':
			b.WriteByte('\\')
		case 'n':
			b.WriteByte('\n')
		case 'r':
			b.WriteByte('\r')
		default:
			return "", errBadEscape
		}
	}
	return b.String(), nil
}

// isHex is whether s is n hexadecimal digits, either case.
func isHex(s string, n int) bool {
	if len(s) != n {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i] | 0x20
		if (c < '0' || c > '9') && (c < 'a' || c > 'f') {
			return false
		}
	}
	return true
}

// parseCheckLine reads one line of a checksum list: GNU's "DIGEST  name"
// (or " *name", or a single space), or BSD's "TAG (name) = DIGEST", either
// one starting with a backslash when the name is escaped. hexLen is the
// digest's length in hex; false is a line that is none of these.
func parseCheckLine(line, tag string, hexLen int) (checkEntry, bool) {
	line = strings.TrimSuffix(line, "\r")
	escaped := strings.HasPrefix(line, "\\")
	line = strings.TrimLeft(strings.TrimPrefix(line, "\\"), " \t")
	e, ok := splitBSDLine(line, tag)
	if !ok {
		e, ok = splitGNULine(line, hexLen)
	}
	if !ok || e.name == "" || !isHex(e.digest, hexLen) {
		return checkEntry{}, false
	}
	if escaped {
		name, err := unescapeName(e.name)
		e.name = name
		return e, err == nil
	}
	return e, true
}

// splitBSDLine is "TAG (name) = DIGEST" taken apart.
func splitBSDLine(line, tag string) (checkEntry, bool) {
	rest, ok := strings.CutPrefix(line, tag+" (")
	if !ok {
		return checkEntry{}, false
	}
	i := strings.LastIndex(rest, ") = ")
	if i < 0 {
		return checkEntry{}, false
	}
	return checkEntry{name: rest[:i], digest: rest[i+4:]}, true
}

// splitGNULine is "DIGEST  name", "DIGEST *name" or "DIGEST name" taken
// apart.
func splitGNULine(line string, hexLen int) (checkEntry, bool) {
	if len(line) < hexLen+2 || line[hexLen] != ' ' {
		return checkEntry{}, false
	}
	name := line[hexLen+1:]
	if name[0] == ' ' || name[0] == '*' {
		name = name[1:]
	}
	return checkEntry{digest: line[:hexLen], name: name}, true
}

// parseSize reads od's -j/-N value: decimal, 0x hex or 0 octal, with an
// optional multiplier suffix (see sizeSuffixes). Overflow is refused.
func parseSize(s string) (uint64, error) {
	digits := numberPrefix(s)
	mult, ok := sizeSuffixes[s[len(digits):]]
	n, err := strconv.ParseUint(digits, 0, 64)
	if !ok || err != nil {
		return 0, errBadSize
	}
	hi, lo := bits.Mul64(n, mult)
	if hi != 0 {
		return 0, errBadSize
	}
	return lo, nil
}

// numberPrefix is the number at the start of s: 0x and hex digits, or
// decimal (octal with a leading 0) digits.
func numberPrefix(s string) string {
	set, start := "0123456789", 0
	if strings.HasPrefix(s, "0x") || strings.HasPrefix(s, "0X") {
		set, start = "0123456789abcdefABCDEF", 2
	}
	rest := strings.TrimLeft(s[start:], set)
	return s[:len(s)-len(rest)]
}

// lcm is the least common multiple of two positive numbers.
func lcm(a, b int) int {
	x, y := a, b
	for y != 0 {
		x, y = y, x%y
	}
	return a / x * b
}

// littleEndian is b read as an unsigned little-endian number (b is at most
// eight bytes).
func littleEndian(b []byte) uint64 {
	var v uint64
	for i := len(b) - 1; i >= 0; i-- {
		v = v<<8 | uint64(b[i])
	}
	return v
}

// signExtend is the low size bytes of v read as a two's-complement number.
func signExtend(v uint64, size int) int64 {
	shift := uint(64 - 8*size)
	return int64(v<<shift) >> shift // #nosec G115 -- deliberate two's-complement reinterpretation of the bits
}

// padLeft is s right-aligned in width columns (s whole when it is wider).
func padLeft(s string, width int) string {
	if len(s) >= width {
		return s
	}
	return strings.Repeat(" ", width-len(s)) + s
}

// zeroPad is s with leading zeros to width digits.
func zeroPad(s string, width int) string {
	if len(s) >= width {
		return s
	}
	return strings.Repeat("0", width-len(s)) + s
}

// expandBareWidth gives od's -w and --width written alone (GNU's optional
// argument: 32) their value, so the flag package can read them; a value
// must be attached (-w8, --width=8), as GNU reads it.
func expandBareWidth(args []string) []string {
	out := make([]string, 0, len(args))
	for i, a := range args {
		if a == "--" {
			return append(out, args[i:]...)
		}
		switch a {
		case "-w", "--w":
			a = "--w=" + bareWidthValue
		case "-width", "--width":
			a = "--width=" + bareWidthValue
		}
		out = append(out, a)
	}
	return out
}

// printableText is b with every byte outside printable ASCII shown as a
// dot, od's z trailer.
func printableText(b []byte) string {
	out := make([]byte, len(b))
	for i, c := range b {
		out[i] = '.'
		if c >= ' ' && c <= '~' {
			out[i] = c
		}
	}
	return string(out)
}
