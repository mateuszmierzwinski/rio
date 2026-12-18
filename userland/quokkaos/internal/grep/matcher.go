package grep

import (
	"regexp"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/posixre"
)

// nonWord is a character that is not part of a word for -w: anything but
// a letter, a digit or an underscore, GNU's [[:alnum:]_].
const nonWord = `[^\p{L}\p{N}_]`

// regexMatcher selects lines its expression matches anywhere (or, built
// for -x, as a whole). It matches leftmost-longest, as POSIX does.
type regexMatcher struct {
	re *regexp.Regexp
}

// wordMatcher selects lines where a match stands as a whole word (-w):
// a non-word character or the line's edge on both sides. A match that is
// not one is retried shorter, and then further along, as GNU does: first
// finds a word anywhere, mid one after the character a search resumes on.
type wordMatcher struct {
	first, mid *regexp.Regexp
}

// noMatcher is an empty pattern list (-f of an empty file): nothing matches.
type noMatcher struct{}

// newMatcher compiles every pattern into one matcher, in the syntax o's
// mode names, honouring -i, -w and -x (which wins over -w).
func newMatcher(patterns []string, o *options) (lineMatcher, error) {
	if len(patterns) == 0 {
		return noMatcher{}, nil
	}
	alt, err := alternation(patterns, o.mode)
	if err != nil {
		return nil, err
	}
	switch {
	case o.lineRegexp:
		return newRegexMatcher(`^(?:`+alt+`)$`, o.ignoreCase)
	case o.wordRegexp:
		return newWordMatcher(alt, o.ignoreCase)
	}
	return newRegexMatcher(alt, o.ignoreCase)
}

// alternation is the patterns, each translated through posixre and
// checked on its own (so an error names the bad one), joined with |.
func alternation(patterns []string, mode matchMode) (string, error) {
	opts := posixre.Options{Extended: mode == modeExtended, Literal: mode == modeFixed}
	parts := make([]string, 0, len(patterns))
	for _, p := range patterns {
		expr, err := posixre.Translate(p, opts)
		if err != nil {
			return "", err
		}
		if _, err := regexp.Compile(expr); err != nil {
			return "", err
		}
		parts = append(parts, "(?:"+expr+")")
	}
	return strings.Join(parts, "|"), nil
}

// compileLongest compiles expr, folding case when asked, to match
// leftmost-longest.
func compileLongest(expr string, fold bool) (*regexp.Regexp, error) {
	if fold {
		expr = "(?i)" + expr
	}
	re, err := regexp.Compile(expr)
	if err != nil {
		return nil, err
	}
	re.Longest()
	return re, nil
}

// newRegexMatcher is a regexMatcher over expr.
func newRegexMatcher(expr string, fold bool) (lineMatcher, error) {
	re, err := compileLongest(expr, fold)
	if err != nil {
		return nil, err
	}
	return regexMatcher{re: re}, nil
}

// newWordMatcher is a wordMatcher over alt: group 1 is the match, guarded
// by a non-word character (or an edge) on each side.
func newWordMatcher(alt string, fold bool) (lineMatcher, error) {
	tail := `)(?:` + nonWord + `|$)`
	first, err := compileLongest(`(?:^|`+nonWord+`)(`+alt+tail, fold)
	if err != nil {
		return nil, err
	}
	mid, err := compileLongest(nonWord+`(`+alt+tail, fold)
	if err != nil {
		return nil, err
	}
	return wordMatcher{first: first, mid: mid}, nil
}

// matches is whether line holds a match.
func (m regexMatcher) matches(line []byte) bool { return m.re.Match(line) }

// spans are the non-empty matches, as -o prints them.
func (m regexMatcher) spans(line []byte) [][2]int {
	var out [][2]int
	for _, loc := range m.re.FindAllIndex(line, -1) {
		if loc[1] > loc[0] {
			out = append(out, [2]int{loc[0], loc[1]})
		}
	}
	return out
}

// find is the first whole-word match starting at pos or later. A search
// from inside the line starts one character early, so the guard sees the
// character before pos while the pattern's own ^ cannot match there.
func (m wordMatcher) find(line []byte, pos int) (start, end int, ok bool) {
	base, re := 0, m.first
	if pos > 0 {
		base, re = pos-1, m.mid
	}
	loc := re.FindSubmatchIndex(line[base:])
	if loc == nil {
		return 0, 0, false
	}
	return base + loc[2], base + loc[3], true
}

// matches is whether line holds a whole-word match.
func (m wordMatcher) matches(line []byte) bool {
	_, _, ok := m.find(line, 0)
	return ok
}

// spans are the non-empty whole-word matches, as -o prints them.
func (m wordMatcher) spans(line []byte) [][2]int {
	var out [][2]int
	for pos := 0; pos <= len(line); {
		s, e, ok := m.find(line, pos)
		if !ok {
			break
		}
		if e > s {
			out = append(out, [2]int{s, e})
			pos = e
			continue
		}
		pos = nextRuneStart(line, s)
	}
	return out
}

// matches is false: there is no pattern.
func (noMatcher) matches([]byte) bool { return false }

// spans is none.
func (noMatcher) spans([]byte) [][2]int { return nil }
