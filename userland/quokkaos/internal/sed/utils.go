package sed

import (
	"path"
	"regexp"
	"strings"
	"unicode"
	"unicode/utf8"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/posixre"
)

// valueLetters are sed's short options that take a value.
const valueLetters = "efl"

// longValueOptions are the long options that may take their value as the
// next argument.
var longValueOptions = map[string]bool{"--expression": true, "--file": true, "--line-length": true}

// textEscapes are the backslash escapes GNU sed reads in a, i and c text,
// in a replacement and in a regex.
var textEscapes = map[byte]byte{'n': '\n', 't': '\t', 'a': '\a', 'f': '\f', 'v': '\v', 'r': '\r'}

// caseOps are the replacement's case conversions.
var caseOps = map[byte]bool{'U': true, 'L': true, 'u': true, 'l': true, 'E': true}

// splitInPlace rewrites -i's optional suffix, which the flag package cannot
// read, into --in-place=SUFFIX: "-i" and "--in-place" become
// "--in-place=", "-ni.bak" becomes "-n" "--in-place=.bak". A value-taking
// option's value (-e 's/-i/x/') is passed through untouched.
func splitInPlace(args []string) []string {
	var out []string
	for i := 0; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--":
			return append(out, args[i:]...)
		case a == "--in-place":
			out = append(out, "--in-place=")
		case longValueOptions[a] && i+1 < len(args):
			out, i = append(out, a, args[i+1]), i+1
		case len(a) < 2 || a[0] != '-' || a[1] == '-':
			out = append(out, a)
		default:
			var skip bool
			out, skip = appendCluster(out, a, args[i+1:])
			if skip {
				i++
			}
		}
	}
	return out
}

// appendCluster appends one short-option cluster, splitting -i[SUFFIX] off
// it. skip is whether the cluster ends in a value letter whose value is the
// next argument, which was appended too.
func appendCluster(out []string, a string, rest []string) ([]string, bool) {
	for j := 1; j < len(a); j++ {
		c := a[j]
		if c == 'i' {
			if j > 1 {
				out = append(out, a[:j])
			}
			return append(out, "--in-place="+a[j+1:]), false
		}
		if strings.IndexByte(valueLetters, c) < 0 {
			continue
		}
		if j == len(a)-1 && len(rest) > 0 {
			return append(out, a, rest[0]), true
		}
		return append(out, a), false
	}
	return append(out, a), false
}

// convertSedEscapes turns sed's \n, \t and kin in a regex into the
// characters themselves, which posixre then takes literally; every other
// backslash pair (\\, \., \() is left for posixre.
func convertSedEscapes(raw string) string {
	if !strings.Contains(raw, `\`) {
		return raw
	}
	var b strings.Builder
	for i := 0; i < len(raw); i++ {
		if raw[i] != '\\' || i+1 >= len(raw) {
			b.WriteByte(raw[i])
			continue
		}
		i++
		if r, ok := textEscapes[raw[i]]; ok {
			b.WriteByte(r)
			continue
		}
		b.WriteByte('\\')
		b.WriteByte(raw[i])
	}
	return b.String()
}

// compileRegex compiles a sed regex: BRE or ERE through posixre, I for case
// folding, M for ^ and $ at each line. Without M, . matches a newline in
// the pattern space, as POSIX's does.
func compileRegex(raw string, ere, icase, multiline bool) (*regexp.Regexp, error) {
	expr, err := posixre.Translate(convertSedEscapes(raw), posixre.Options{Extended: ere})
	if err != nil {
		return nil, err
	}
	flags := "s"
	if multiline {
		flags = "m"
	}
	if icase {
		flags += "i"
	}
	return regexp.Compile("(?" + flags + ")" + expr)
}

// parseReplacement splits an s command's replacement into literal text,
// group references (& is group 0) and case conversions. maxRef is the
// highest group referred to.
func parseReplacement(raw string) (parts []replPart, maxRef int) {
	for i := 0; i < len(raw); i++ {
		c := raw[i]
		switch {
		case c == '&':
			parts = append(parts, replPart{kind: replGroup})
		case c == '\\' && i+1 < len(raw):
			i++
			part := escapedReplPart(raw[i])
			maxRef = max(maxRef, part.group)
			parts = appendReplPart(parts, part)
		default:
			parts = appendReplPart(parts, replPart{kind: replLiteral, text: string(c)})
		}
	}
	return parts, maxRef
}

// escapedReplPart is what a backslash and d stand for in a replacement.
func escapedReplPart(d byte) replPart {
	switch {
	case d >= '0' && d <= '9':
		return replPart{kind: replGroup, group: int(d - '0')}
	case caseOps[d]:
		return replPart{kind: replCase, op: d}
	}
	if r, ok := textEscapes[d]; ok {
		return replPart{kind: replLiteral, text: string(r)}
	}
	return replPart{kind: replLiteral, text: string(d)}
}

// appendReplPart appends part, merging it into a literal before it.
func appendReplPart(parts []replPart, part replPart) []replPart {
	if n := len(parts); n > 0 && part.kind == replLiteral && parts[n-1].kind == replLiteral {
		parts[n-1].text += part.text
		return parts
	}
	return append(parts, part)
}

// expandReplacement is the replacement for one match: loc is the match's
// submatch indexes in src.
func expandReplacement(parts []replPart, src string, loc []int) string {
	var cb caseBuilder
	for _, p := range parts {
		switch p.kind {
		case replLiteral:
			cb.add(p.text)
		case replGroup:
			cb.add(groupText(src, loc, p.group))
		case replCase:
			cb.setCase(p.op)
		}
	}
	return string(cb.out)
}

// groupText is submatch n of a match, "" when it did not take part.
func groupText(src string, loc []int, n int) string {
	if 2*n+1 >= len(loc) || loc[2*n] < 0 {
		return ""
	}
	return src[loc[2*n]:loc[2*n+1]]
}

// setCase applies one of \U \L \u \l \E.
func (cb *caseBuilder) setCase(op byte) {
	switch op {
	case 'U', 'L':
		cb.mode, cb.once = op, 0
	case 'u', 'l':
		cb.once = op
	default:
		cb.mode, cb.once = 0, 0
	}
}

// add writes s, its first character under a pending \u or \l and the rest
// under \U or \L.
func (cb *caseBuilder) add(s string) {
	if s == "" {
		return
	}
	if cb.once != 0 {
		r, size := utf8.DecodeRuneInString(s)
		cb.out = utf8.AppendRune(cb.out, convertRune(r, cb.once))
		s, cb.once = s[size:], 0
	}
	if cb.mode == 0 {
		cb.out = append(cb.out, s...)
		return
	}
	for _, r := range s {
		cb.out = utf8.AppendRune(cb.out, convertRune(r, cb.mode))
	}
}

// convertRune is r upper-cased for U and u, lower-cased for L and l.
func convertRune(r rune, op byte) rune {
	if op == 'U' || op == 'u' {
		return unicode.ToUpper(r)
	}
	return unicode.ToLower(r)
}

// decodeYString is one of y's strings as characters: \\ is a backslash,
// \n a newline and \t a tab (an escaped delimiter is already plain).
func decodeYString(s string) []rune {
	var out []rune
	for i := 0; i < len(s); {
		r, size := utf8.DecodeRuneInString(s[i:])
		i += size
		if r != '\\' || i >= len(s) {
			out = append(out, r)
			continue
		}
		if e, ok := textEscapes[s[i]]; ok {
			out, i = append(out, rune(e)), i+1
			continue
		}
		if s[i] == '\\' {
			out, i = append(out, '\\'), i+1
			continue
		}
		out = append(out, r)
	}
	return out
}

// buildTranslit is y's table from its two strings; ok is false when they
// are of different lengths.
func buildTranslit(from, to string) (map[rune]rune, bool) {
	src, dst := decodeYString(from), decodeYString(to)
	if len(src) != len(dst) {
		return nil, false
	}
	tab := make(map[rune]rune, len(src))
	for i, r := range src {
		tab[r] = dst[i]
	}
	return tab, true
}

// translit is s with y's table applied.
func translit(s string, tab map[rune]rune) string {
	return strings.Map(func(r rune) rune {
		if t, ok := tab[r]; ok {
			return t
		}
		return r
	}, s)
}

// stepMatches is whether line matches first~step: first, first+step, ...;
// a step of 0 matches first alone.
func stepMatches(line, first, step int) bool {
	if step <= 0 {
		return line == first
	}
	return line >= first && (line-first)%step == 0
}

// backupName is -i SUFFIX's backup of file: file+SUFFIX, or SUFFIX with
// each * replaced by the file's base name, in the file's directory unless
// it names one of its own.
func backupName(file, suffix string) string {
	if !strings.Contains(suffix, "*") {
		return file + suffix
	}
	name := strings.ReplaceAll(suffix, "*", path.Base(file))
	if strings.Contains(name, "/") {
		return name
	}
	return path.Join(path.Dir(file), name)
}

// isBlank is a space or a tab, which GNU skips within a command.
func isBlank(c byte) bool { return c == ' ' || c == '\t' }

// isSpace is any white space, which separates commands.
func isSpace(c byte) bool { return isBlank(c) || c == '\n' || c == '\r' || c == '\v' || c == '\f' }

// isDigit is an ASCII digit.
func isDigit(c byte) bool { return c >= '0' && c <= '9' }
