// Package strftime prints a time by a strftime(3) format, as GNU date's
// +FORMAT does: every conversion of the C locale (%a %A %b %B %c %C %d %D
// %e %F %g %G %h %H %I %j %k %l %m %M %n %N %p %P %r %R %s %S %t %T %u %U
// %V %w %W %x %X %y %Y %z %:z %::z %:::z %Z %%), GNU's padding flags (-
// none, _ spaces, 0 zeros), ^ (upper case) and # (swapped case), a field
// width, and the E and O modifiers, which the C locale ignores. An unknown
// conversion is printed as written, as GNU's is. The shell's date builtin
// and coreutils' date share it.
package strftime

import (
	"strconv"
	"strings"
	"time"
)

// maxWidth bounds a conversion's field width, so `%999999999Y` cannot
// allocate gigabytes; wider requests are clamped.
const maxWidth = 1024

// Format is t printed by format.
func Format(t time.Time, format string) string {
	var b strings.Builder
	for i := 0; i < len(format); {
		if format[i] != '%' {
			b.WriteByte(format[i])
			i++
			continue
		}
		text, n := directive(t, format[i:])
		b.WriteString(text)
		i += n
	}
	return b.String()
}

// directive is the conversion at the start of s (which begins with %)
// rendered, and its length. One that is cut short or unknown is its own
// text.
func directive(t time.Time, s string) (string, int) {
	sp, n := parseSpec(s)
	if n > len(s) {
		return s, len(s)
	}
	conv, ok := conversions[sp.verb]
	if !ok || (sp.colons > 0 && sp.verb != 'z') {
		return s[:n], n
	}
	return conv.render(t, sp), n
}

// parseSpec reads %, the flags, the width, the colons, an E or O modifier
// and the conversion letter. The length is past the end of s when the
// letter is missing.
func parseSpec(s string) (spec, int) {
	var sp spec
	j := 1
	for ; j < len(s) && strings.IndexByte("-_0^#", s[j]) >= 0; j++ {
		sp.setFlag(s[j])
	}
	digits := j
	for j < len(s) && s[j] >= '0' && s[j] <= '9' {
		j++
	}
	if j > digits {
		w, _ := strconv.Atoi(s[digits:min(j, digits+6)])
		sp.width = min(w, maxWidth)
	}
	for ; j < len(s) && s[j] == ':'; j++ {
		sp.colons++
	}
	if j < len(s) && (s[j] == 'E' || s[j] == 'O') {
		j++
	}
	if j >= len(s) {
		return sp, len(s) + 1
	}
	sp.verb = s[j]
	return sp, j + 1
}

// setFlag records one flag character.
func (sp *spec) setFlag(c byte) {
	switch c {
	case '^':
		sp.upper = true
	case '#':
		sp.swap = true
	default:
		sp.pad = c
	}
}
