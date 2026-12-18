package regress

import (
	"bufio"
	"sort"
	"strconv"
	"strings"
)

// ServiceStates parses `rc-status` output into service name → state, for
// lines of the form ` name   [ state ]`. Runlevel headers and anything else
// are skipped; a name listed twice keeps its last state.
func ServiceStates(out string) map[string]string {
	states := map[string]string{}
	sc := bufio.NewScanner(strings.NewReader(out))
	for sc.Scan() {
		name, state, ok := serviceLine(sc.Text())
		if ok {
			states[name] = state
		}
	}
	return states
}

// serviceLine splits one ` name [ state ]` line; ok is false for any other.
func serviceLine(line string) (name, state string, ok bool) {
	open := strings.LastIndex(line, "[")
	end := strings.LastIndex(line, "]")
	if open < 0 || end < open {
		return "", "", false
	}
	name = strings.TrimSpace(line[:open])
	state = strings.TrimSpace(line[open+1 : end])
	if name == "" || state == "" || strings.ContainsAny(name, " \t") {
		return "", "", false
	}
	return name, state, true
}

// NotStarted lists, sorted, every wanted service whose state is not
// "started" — absent ones included, reported as "missing".
func NotStarted(states map[string]string, wanted []string) []string {
	var bad []string
	for _, name := range wanted {
		switch state, ok := states[name]; {
		case !ok:
			bad = append(bad, name+" (missing)")
		case state != "started":
			bad = append(bad, name+" ("+state+")")
		}
	}
	sort.Strings(bad)
	return bad
}

// StripTerminal removes ANSI escape sequences (CSI and two-byte ESC forms)
// and carriage returns from a terminal transcript, so a screen's text can
// be searched as plain text.
func StripTerminal(s string) string {
	var b strings.Builder
	b.Grow(len(s))
	for i := 0; i < len(s); i++ {
		switch {
		case s[i] == 0x1b:
			i = skipEscape(s, i)
		case s[i] != '\r':
			b.WriteByte(s[i])
		}
	}
	return b.String()
}

// skipEscape returns the index of the last byte of the escape sequence that
// starts at s[i] (an ESC), per ECMA-48: a CSI (`ESC [` parameters, final byte
// 0x40–0x7E), or ESC, any intermediate bytes (0x20–0x2F) and one final byte
// — `ESC ( B`, a charset designation terminals send, is three bytes, not two.
func skipEscape(s string, i int) int {
	if i+1 < len(s) && s[i+1] == '[' {
		return skipCSI(s, i+2)
	}
	j := i + 1
	for j < len(s) && s[j] >= 0x20 && s[j] <= 0x2f {
		j++
	}
	return min(j, len(s)-1)
}

// skipCSI returns the index of a CSI's final byte, searching from j, or the
// last index when the sequence is cut off.
func skipCSI(s string, j int) int {
	for ; j < len(s); j++ {
		if s[j] >= 0x40 && s[j] <= 0x7e {
			return j
		}
	}
	return len(s) - 1
}

// Truncate shortens s to at most n bytes for a report, marking the cut.
func Truncate(s string, n int) string {
	if len(s) <= n {
		return s
	}
	return s[:n] + "…"
}

// HTTPURL is the URL of path on host at port.
func HTTPURL(host string, port int, path string) string {
	return "http://" + host + ":" + strconv.Itoa(port) + path
}

// ValidScratchPath accepts the NanoG check's scratch file only as an absolute
// path of letters, digits and `._-/`, with no `..` segment: it is put into
// shell commands on the board (`rm -f <path>`), so anything a shell would
// interpret is refused rather than quoted.
func ValidScratchPath(p string) bool {
	if len(p) < 2 || len(p) > 255 || p[0] != '/' || strings.Contains(p, "..") {
		return false
	}
	for _, r := range p {
		if !scratchRune(r) {
			return false
		}
	}
	return true
}

// scratchRune is one character ValidScratchPath allows.
func scratchRune(r rune) bool {
	return r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' ||
		r == '.' || r == '_' || r == '-' || r == '/'
}
