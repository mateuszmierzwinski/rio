package pattern

import "strings"

// classes are the POSIX character classes, for the C locale.
var classes = map[string]charClass{
	"alpha": alphaClass{}, "digit": digitClass{}, "alnum": alnumClass{}, "upper": upperClass{},
	"lower": lowerClass{}, "space": spaceClass{}, "blank": blankClass{}, "punct": punctClass{},
	"print": printClass{}, "graph": graphClass{}, "cntrl": cntrlClass{}, "xdigit": xdigitClass{},
}

type (
	alphaClass  struct{}
	digitClass  struct{}
	alnumClass  struct{}
	upperClass  struct{}
	lowerClass  struct{}
	spaceClass  struct{}
	blankClass  struct{}
	punctClass  struct{}
	printClass  struct{}
	graphClass  struct{}
	cntrlClass  struct{}
	xdigitClass struct{}
)

func (alphaClass) has(c byte) bool { return isUpper(c) || isLower(c) }
func (digitClass) has(c byte) bool { return isDigit(c) }
func (alnumClass) has(c byte) bool { return isUpper(c) || isLower(c) || isDigit(c) }
func (upperClass) has(c byte) bool { return isUpper(c) }
func (lowerClass) has(c byte) bool { return isLower(c) }
func (spaceClass) has(c byte) bool { return c == ' ' || c >= '\t' && c <= '\r' }
func (blankClass) has(c byte) bool { return c == ' ' || c == '\t' }
func (punctClass) has(c byte) bool {
	return c > ' ' && c < 0x7f && !isUpper(c) && !isLower(c) && !isDigit(c)
}
func (printClass) has(c byte) bool { return c >= ' ' && c < 0x7f }
func (graphClass) has(c byte) bool { return c > ' ' && c < 0x7f }
func (cntrlClass) has(c byte) bool { return c < ' ' || c == 0x7f }
func (xdigitClass) has(c byte) bool {
	return isDigit(c) || c >= 'a' && c <= 'f' || c >= 'A' && c <= 'F'
}

func isUpper(c byte) bool { return c >= 'A' && c <= 'Z' }
func isLower(c byte) bool { return c >= 'a' && c <= 'z' }
func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// HasMeta reports whether pattern contains an unescaped `*`, `?` or `[` —
// whether it can match anything other than its own literal text.
func HasMeta(pattern string) bool {
	for i := 0; i < len(pattern); i++ {
		switch pattern[i] {
		case '\\':
			i++
		case '*', '?', '[':
			return true
		}
	}
	return false
}

// Escape quotes every byte of s that is special in a pattern, so the result
// matches s literally.
func Escape(s string) string {
	if !strings.ContainsAny(s, `*?[]\`) {
		return s
	}
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if strings.IndexByte(`*?[]\`, s[i]) >= 0 {
			b.WriteByte('\\')
		}
		b.WriteByte(s[i])
	}
	return b.String()
}

// Unescape removes the backslashes that quote bytes in a pattern, giving the
// literal text a pattern without metacharacters stands for.
func Unescape(pattern string) string {
	if !strings.Contains(pattern, `\`) {
		return pattern
	}
	var b strings.Builder
	for i := 0; i < len(pattern); i++ {
		if pattern[i] == '\\' && i+1 < len(pattern) {
			i++
		}
		b.WriteByte(pattern[i])
	}
	return b.String()
}
