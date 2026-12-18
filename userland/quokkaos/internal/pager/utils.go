package pager

import (
	"bufio"
	"errors"
	"regexp"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/termtext"
)

// The sequences a search match is drawn between: reverse video, as less
// shows it.
const (
	highlightOn  = "\x1b[7m"
	highlightOff = "\x1b[27m"
)

// readLine is the next line of r without its line end, and how many bytes
// it took. A line longer than r's buffer comes back in pieces of that
// size; err is set at the end of input, possibly with a last line.
func readLine(r *bufio.Reader) (string, int, error) {
	chunk, err := r.ReadSlice('\n')
	if errors.Is(err, bufio.ErrBufferFull) {
		err = nil
	}
	return trimLineEnd(string(chunk)), len(chunk), err
}

// trimLineEnd drops a line's \n, and the \r of a \r\n before it.
func trimLineEnd(s string) string {
	s = strings.TrimSuffix(s, "\n")
	return strings.TrimSuffix(s, "\r")
}

// layoutLine is how a line fills screen rows width columns wide: wrapped
// onto as many rows as it needs, or cut at the edge when chop is set. The
// byte ranges in matches ([start, end) pairs, in order) are drawn
// highlighted. Control characters show as ^X and tabs reach their stops,
// so nothing in the text can move the cursor.
func layoutLine(line string, width int, chop bool, matches [][]int) []string {
	var rows []string
	var b strings.Builder
	rowCol, col, lit := 0, 0, false
	for i, r := range line {
		w := termtext.RuneWidth(r, col)
		if rowCol > 0 && rowCol+w > width {
			if chop {
				break
			}
			rows = append(rows, closeRow(&b, lit))
			rowCol = 0
			lit = reopenHighlight(&b, lit)
		}
		if on := inMatch(matches, i); on != lit {
			b.WriteString(highlightSwitch(on))
			lit = on
		}
		b.WriteString(termtext.Visible(r, col))
		rowCol, col = rowCol+w, col+w
	}
	return append(rows, closeRow(&b, lit))
}

// closeRow is the row built so far, its highlight ended, and b emptied.
func closeRow(b *strings.Builder, lit bool) string {
	if lit {
		b.WriteString(highlightOff)
	}
	row := b.String()
	b.Reset()
	return row
}

// reopenHighlight starts a continuation row highlighted when the match ran
// across the wrap, answering whether it did.
func reopenHighlight(b *strings.Builder, lit bool) bool {
	if lit {
		b.WriteString(highlightOn)
	}
	return lit
}

// highlightSwitch is the sequence that turns highlighting on or off.
func highlightSwitch(on bool) string {
	if on {
		return highlightOn
	}
	return highlightOff
}

// inMatch is whether byte i falls inside one of the ranges in matches.
func inMatch(matches [][]int, i int) bool {
	for _, m := range matches {
		if i >= m[0] && i < m[1] {
			return true
		}
	}
	return false
}

// compilePattern is a search pattern as a regular expression, as less
// takes it; text that is not a valid expression is searched for as typed,
// so a stray bracket still finds itself. ignoreCase makes it match either
// case.
func compilePattern(pattern string, ignoreCase bool) *regexp.Regexp {
	prefix := ""
	if ignoreCase {
		prefix = "(?i)"
	}
	if re, err := regexp.Compile(prefix + pattern); err == nil {
		return re
	}
	return regexp.MustCompile(prefix + regexp.QuoteMeta(pattern))
}

// percent is part of whole as a whole percentage, 100 for an empty whole.
func percent(part, whole int) int {
	if whole <= 0 {
		return 100
	}
	return min(part*100/whole, 100)
}
