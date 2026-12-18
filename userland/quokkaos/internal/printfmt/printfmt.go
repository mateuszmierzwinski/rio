// Package printfmt is printf's formatting, shared by the shell's printf
// builtin and coreutils' printf: a FORMAT expanded against its arguments
// the way GNU printf does — the format reused while arguments remain, C's
// conversions (%d %i %u %o %x %X %e %E %f %F %g %G %s %c), %b (an argument
// with its backslash escapes expanded), %q (an argument quoted for the
// shell) and the format's own backslash escapes. It also expands echo -e's
// escapes. It knows nothing of a shell or of a command's streams.
package printfmt

import (
	"fmt"
	"strconv"
	"strings"
)

// maxPrintfWidth bounds a printf field width or precision, so a hostile
// `%999999999d` cannot allocate gigabytes; wider requests are clamped.
const maxPrintfWidth = 1 << 16

// Format runs printf: format expanded against args, reused while arguments
// remain. It returns the text, the complaints about arguments (printing
// goes on past them, as printf's does) and whether the format itself was
// invalid, which stops printing at the bad conversion.
func Format(format string, args []string) (string, []string, bool) {
	f := &formatter{args: args}
	for {
		f.used = false
		f.pass(format)
		if f.bad || f.stop || !f.used || f.next >= len(args) {
			return f.out.String(), f.errs, f.bad
		}
	}
}

// pass expands the format once.
func (f *formatter) pass(format string) {
	for i := 0; i < len(format) && !f.bad && !f.stop; {
		switch format[i] {
		case '\\':
			text, n, _ := escapeAt(format[i:], false)
			f.out.WriteString(text)
			i += n
		case '%':
			i += f.conversion(format[i:])
		default:
			f.out.WriteByte(format[i])
			i++
		}
	}
}

// conversion handles the %… at the start of spec and returns its length.
func (f *formatter) conversion(spec string) int {
	if strings.HasPrefix(spec, "%%") {
		f.out.WriteByte('%')
		return 2
	}
	cs, n := f.parseSpec(spec)
	if n > len(spec) {
		f.errs, f.bad = append(f.errs, fmt.Sprintf("`%s': missing format character", spec)), true
		return n
	}
	v, ok := verbs[cs.verb]
	if !ok {
		f.errs, f.bad = append(f.errs, fmt.Sprintf("`%c': invalid format character", cs.verb)), true
		return n
	}
	v.render(f, cs)
	return n
}

// parseSpec reads flags, width and precision (either may be *) and the
// conversion letter. The length is past the end when the letter is missing.
func (f *formatter) parseSpec(spec string) (convSpec, int) {
	var cs convSpec
	j := 1 + len(spanOf(spec[1:], "-+ #0"))
	cs.flags = spec[1:j]
	cs.width, j = f.number(spec, j)
	if j < len(spec) && spec[j] == '.' {
		cs.hasPrec = true
		cs.precision, j = f.number(spec, j+1)
	}
	j += len(spanOf(spec[j:], "hlLjzt")) // C length modifiers: accepted and ignored (q is %q here)
	if j >= len(spec) {
		return cs, len(spec) + 1
	}
	cs.verb = spec[j]
	return cs, j + 1
}

// number reads a width or precision at spec[j:]: digits, or * for the next
// argument. It is clamped to maxPrintfWidth.
func (f *formatter) number(spec string, j int) (string, int) {
	if j < len(spec) && spec[j] == '*' {
		v, _ := parseCInt(f.arg())
		return strconv.FormatInt(clampWidth(v), 10), j + 1
	}
	digits := spanOf(spec[j:], "0123456789")
	if digits == "" {
		return "", j
	}
	v, _ := strconv.ParseInt(digits, 10, 64)
	return strconv.FormatInt(clampWidth(v), 10), j + len(digits)
}

// arg takes the next argument ("" when there are none left).
func (f *formatter) arg() string {
	if f.next >= len(f.args) {
		return ""
	}
	f.used = true
	f.next++
	return f.args[f.next-1]
}

// goFormat is the Go format string for a conversion, with verb.
func (cs convSpec) goFormat(verb byte) string {
	s := "%" + cs.flags + cs.width
	if cs.hasPrec {
		s += "." + cs.precision
	}
	return s + string(verb)
}
