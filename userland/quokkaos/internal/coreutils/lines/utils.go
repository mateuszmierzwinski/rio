package lines

import (
	"bytes"
	"errors"
	"math"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// isObsoleteCount is whether a is the old "-NUM" form of a count option
// (head -5, fold -20).
func isObsoleteCount(a string) bool {
	return len(a) > 1 && a[0] == '-' && strings.Trim(a[1:], "0123456789") == ""
}

// rewriteObsoleteCount turns a leading "-NUM" into "-<letter> NUM", the
// form getopt reads; GNU accepts the old form only as the first argument.
func rewriteObsoleteCount(args []string, letter string) []string {
	if len(args) == 0 || !isObsoleteCount(args[0]) {
		return args
	}
	return append([]string{"-" + letter, args[0][1:]}, args[1:]...)
}

// countSuffixes are the multipliers a count may end with, GNU's set.
var countSuffixes = map[string]int64{
	"": 1, "b": 512, "kB": 1000, "K": 1 << 10, "KiB": 1 << 10, "MB": 1e6, "M": 1 << 20, "MiB": 1 << 20,
	"GB": 1e9, "G": 1 << 30, "GiB": 1 << 30, "TB": 1e12, "T": 1 << 40, "TiB": 1 << 40,
}

// parseCount reads an unsigned count with an optional multiplier suffix
// (10, 4K, 1MB). A count too large to hold is the largest one, which reads
// as "everything", as GNU's does.
func parseCount(s string) (int64, error) {
	digits := len(s) - len(strings.TrimLeft(s, "0123456789"))
	mult, ok := countSuffixes[s[digits:]]
	if digits == 0 || !ok {
		return 0, ErrInvalidCount
	}
	n, err := strconv.ParseInt(s[:digits], 10, 64)
	if errors.Is(err, strconv.ErrRange) || n > math.MaxInt64/mult {
		return math.MaxInt64, nil
	}
	return n * mult, err
}

// parseSignedCount reads a head or tail count, keeping a leading + or -.
func parseSignedCount(s string) (signedCount, error) {
	var sign byte
	if s != "" && (s[0] == '+' || s[0] == '-') {
		sign, s = s[0], s[1:]
	}
	n, err := parseCount(s)
	return signedCount{n: n, sign: sign}, err
}

// appendVisible is src appended to dst as cat -v and -T show it: tabs as
// ^I with tabs, and with nonprint control bytes as ^X, DEL as ^? and bytes
// above 127 as M- followed by the low seven bits' form.
func appendVisible(dst, src []byte, tabs, nonprint bool) []byte {
	for _, c := range src {
		dst = appendVisibleByte(dst, c, tabs, nonprint)
	}
	return dst
}

// appendVisibleByte is one byte of appendVisible.
func appendVisibleByte(dst []byte, c byte, tabs, nonprint bool) []byte {
	switch {
	case c == '\t' && tabs:
		return append(dst, '^', 'I')
	case c == '\t' || !nonprint:
		return append(dst, c)
	case c >= 0x80:
		return appendControl(append(dst, 'M', '-'), c-0x80)
	}
	return appendControl(dst, c)
}

// appendControl is a seven-bit byte in caret notation when it is a control
// byte (^A, ^?), itself otherwise.
func appendControl(dst []byte, c byte) []byte {
	switch {
	case c == 0x7f:
		return append(dst, '^', '?')
	case c < 0x20:
		return append(dst, '^', c+'@')
	}
	return append(dst, c)
}

// splitRecords cuts data into tac's records: each ending with sep, or
// beginning with it when before; a last record may lack it.
func splitRecords(data, sep []byte, before bool) [][]byte {
	var recs [][]byte
	start := 0
	for i := 0; ; {
		j := bytes.Index(data[i:], sep)
		if j < 0 {
			break
		}
		cut := i + j
		if !before {
			cut += len(sep)
		}
		if cut > start {
			recs = append(recs, data[start:cut])
		}
		start, i = cut, i+j+len(sep)
	}
	if start < len(data) {
		recs = append(recs, data[start:])
	}
	return recs
}

// reverseRunes is s with its characters in reverse order; a byte that is
// not UTF-8 is moved as one character, unchanged.
func reverseRunes(s string) string {
	b := make([]byte, len(s))
	end := len(s)
	for i := 0; i < len(s); {
		_, size := utf8.DecodeRuneInString(s[i:])
		copy(b[end-size:], s[i:i+size])
		end -= size
		i += size
	}
	return string(b)
}

// foldColumn is the column after r is written at col, as fold counts it:
// one per byte with byteMode, otherwise a backspace steps back, a carriage
// return goes to 0 and a tab to the next multiple of 8.
func foldColumn(col int, r rune, byteMode bool) int {
	switch {
	case byteMode:
		return col + 1
	case r == '\b':
		return max(col-1, 0)
	case r == '\r':
		return 0
	case r == '\t':
		return col + 8 - col%8
	}
	return col + 1
}

// lineColumn is the column at the end of line, written from column 0.
func lineColumn(line []byte, byteMode bool) int {
	col := 0
	for i := 0; i < len(line); {
		r, size := rune(line[i]), 1
		if !byteMode {
			r, size = utf8.DecodeRune(line[i:])
		}
		col = foldColumn(col, r, byteMode)
		i += size
	}
	return col
}

// isBlank is whether r is a space or a tab, isblank's set.
func isBlank(r rune) bool { return r == ' ' || r == '\t' }

// parseTabStops reads -t's argument: one size (a stop every N columns) or
// an ascending list of columns, separated by commas or blanks.
func parseTabStops(s string) (tabStops, error) {
	fields := strings.FieldsFunc(s, func(r rune) bool { return r == ',' || isBlank(r) })
	stops := make([]int, 0, len(fields))
	for _, f := range fields {
		n, err := strconv.Atoi(f)
		if err != nil || n <= 0 || (len(stops) > 0 && n <= stops[len(stops)-1]) {
			return tabStops{}, ErrInvalidTabStops
		}
		stops = append(stops, n)
	}
	switch len(stops) {
	case 0:
		return tabStops{}, ErrInvalidTabStops
	case 1:
		return tabStops{every: stops[0]}, nil
	}
	return tabStops{list: stops}, nil
}

// next is the first tab stop after col; false past a list's last stop.
func (t tabStops) next(col int) (int, bool) {
	if t.every > 0 {
		return col + t.every - col%t.every, true
	}
	i := sort.SearchInts(t.list, col+1)
	if i == len(t.list) {
		return 0, false
	}
	return t.list[i], true
}

// digits is the number of decimal digits of n ≥ 0.
func digits(n int64) int {
	d := 1
	for ; n >= 10; n /= 10 {
		d++
	}
	return d
}

// addInt64 is a+b, and false when that overflows.
func addInt64(a, b int64) (int64, bool) {
	s := a + b
	if (b > 0 && s < a) || (b < 0 && s > a) {
		return 0, false
	}
	return s, true
}

// seqValueFlags are seq's options that take the next word as their value.
var seqValueFlags = map[string]bool{"-s": true, "-f": true, "--separator": true, "--format": true,
	"-separator": true, "-format": true}

// splitSeqArgs separates seq's options from its numbers before getopt
// reads them, so a negative number (seq -5 -1 -10) is an operand rather
// than an unknown option. The word after -s or -f is that option's value
// even when it looks like a number.
func splitSeqArgs(args []string) (opts, nums []string) {
	for i := 0; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--":
			return opts, append(nums, args[i+1:]...)
		case seqValueFlags[a] && i+1 < len(args):
			opts = append(opts, a, args[i+1])
			i++
		case isNumberArg(a):
			nums = append(nums, a)
		default:
			opts = append(opts, a)
		}
	}
	return opts, nums
}

// isNumberArg is whether a reads as a floating point number.
func isNumberArg(a string) bool {
	_, err := strconv.ParseFloat(a, 64)
	return err == nil || errors.Is(err, strconv.ErrRange)
}

// fracDigits is how many digits follow a number's decimal point, or -1
// when it has an exponent, is hexadecimal or is inf or nan: then seq
// prints with %g rather than a fixed precision.
func fracDigits(s string) int {
	if strings.ContainsAny(s, "eExXnN") {
		return -1
	}
	_, frac, ok := strings.Cut(s, ".")
	if !ok {
		return 0
	}
	return len(frac)
}

// translateSeqFormat checks seq -f's format — exactly one floating point
// conversion (%e %f %g, upper case too) beside any %% — and returns it in
// Go's syntax: the C-only ' flag dropped (a no-op in the C locale) and %g
// given C's default precision of 6, which Go's %g lacks.
func translateSeqFormat(f string) (string, error) {
	start, end, err := findDirective(f)
	if err != nil {
		return "", err
	}
	spec, err := translateDirective(f[start:end])
	return f[:start] + spec + f[end:], err
}

// findDirective is where f's one conversion starts and ends.
func findDirective(f string) (start, end int, err error) {
	start = -1
	for i := 0; i < len(f); i++ {
		if f[i] != '%' {
			continue
		}
		if i+1 < len(f) && f[i+1] == '%' {
			i++
			continue
		}
		if start >= 0 {
			return 0, 0, ErrManyDirectives
		}
		start, end = i, directiveEnd(f, i+1)
		i = end - 1
	}
	if start < 0 {
		return 0, 0, ErrNoDirective
	}
	return start, end, nil
}

// directiveEnd is the index after the conversion letter of a directive
// whose flags start at i.
func directiveEnd(f string, i int) int {
	i += len(f[i:]) - len(strings.TrimLeft(f[i:], "-+ #0'"))
	i += len(f[i:]) - len(strings.TrimLeft(f[i:], "0123456789."))
	return min(i+1, len(f))
}

// translateDirective is one checked conversion in Go's syntax.
func translateDirective(d string) (string, error) {
	conv := d[len(d)-1]
	if len(d) < 2 || !strings.ContainsRune("eEfFgG", rune(conv)) {
		return "", ErrUnknownDirective
	}
	body := strings.ReplaceAll(d[1:len(d)-1], "'", "")
	if (conv == 'g' || conv == 'G') && !strings.Contains(body, ".") {
		body += ".6"
	}
	return "%" + body + string(conv), nil
}
