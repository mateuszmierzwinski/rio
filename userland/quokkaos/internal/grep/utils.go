package grep

import (
	"bufio"
	"errors"
	"path"
	"strings"
	"unicode/utf8"
)

// notGiven is a context length (-A, -B, -C) the command line left out.
const notGiven = -1 << 31

// longValueOptions are the long options that take their value as the next
// word when it is not joined with "=".
var longValueOptions = map[string]bool{"--regexp": true, "--file": true, "--max-count": true,
	"--after-context": true, "--before-context": true, "--context": true, "--label": true,
	"--include": true, "--exclude": true, "--exclude-dir": true, "--binary-files": true}

// contextOrDefault is a context length given on its own (-A or -B), else
// the -C one, else none.
func contextOrDefault(n, def int) int {
	switch {
	case n != notGiven:
		return n
	case def != notGiven:
		return def
	}
	return 0
}

// normalizeArgs rewrites what the flag package cannot read as GNU means
// it: -NUM is -C NUM, and a bare --color is --color=auto. The value of an
// option that takes one is passed through untouched (`-e -5` searches for
// "-5"), as is everything after "--".
func normalizeArgs(args []string) []string {
	out := make([]string, 0, len(args))
	for i := 0; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--":
			return append(out, args[i:]...)
		case isContextNumber(a):
			out = append(out, "-C", a[1:])
		case a == "--color" || a == "--colour":
			out = append(out, "--color=auto")
		case takesNextArg(a) && i+1 < len(args):
			out = append(out, a, args[i+1])
			i++
		default:
			out = append(out, a)
		}
	}
	return out
}

// isContextNumber is whether a is -NUM, GNU's short form of -C NUM.
func isContextNumber(a string) bool {
	if len(a) < 2 || a[0] != '-' {
		return false
	}
	for _, c := range a[1:] {
		if c < '0' || c > '9' {
			return false
		}
	}
	return true
}

// takesNextArg is whether the word after a is a's value: a long option
// that takes one, or a short cluster ending in a letter that does (-e,
// -ie, but not -efoo).
func takesNextArg(a string) bool {
	if strings.HasPrefix(a, "--") {
		return longValueOptions[a]
	}
	if len(a) < 2 || a[0] != '-' {
		return false
	}
	for i := 1; i < len(a); i++ {
		switch {
		case strings.IndexByte(shortValues, a[i]) >= 0:
			return i == len(a)-1
		case strings.IndexByte(shortBools, a[i]) < 0:
			return false
		}
	}
	return false
}

// splitPatterns is one PATTERNS argument as its newline-separated patterns.
func splitPatterns(s string) []string {
	return strings.Split(s, "\n")
}

// patternFileLines is a -f file's patterns, one per line: an empty file
// holds none (and matches nothing), its final newline ends a line rather
// than adding an empty pattern.
func patternFileLines(text string) []string {
	if text == "" {
		return nil
	}
	return splitPatterns(strings.TrimSuffix(text, "\n"))
}

// readLine is the next line of br, without its terminator eol, read into
// buf (reused between calls) however long it is. ok is false at the end of
// the input; err is io.EOF there, or the read error.
func readLine(br *bufio.Reader, eol byte, buf *[]byte) (line []byte, ok bool, err error) {
	*buf = (*buf)[:0]
	for {
		chunk, rerr := br.ReadSlice(eol)
		*buf = append(*buf, chunk...)
		if errors.Is(rerr, bufio.ErrBufferFull) {
			continue
		}
		line = *buf
		if len(line) > 0 && line[len(line)-1] == eol {
			return line[:len(line)-1], true, rerr
		}
		return line, len(line) > 0, rerr
	}
}

// globMatchesSuffix is whether glob matches name or one of its suffixes
// that starts just after a slash — GNU's rule for --include, --exclude and
// --exclude-dir, so "*.c" matches "src/a.c" and "src" matches "a/src".
func globMatchesSuffix(glob, name string) bool {
	name = strings.TrimRight(name, "/")
	for {
		if ok, _ := path.Match(glob, name); ok {
			return true
		}
		i := strings.IndexByte(name, '/')
		if i < 0 {
			return false
		}
		name = name[i+1:]
	}
}

// anyGlobMatches is whether one of globs matches name, by globMatchesSuffix.
func anyGlobMatches(globs []string, name string) bool {
	for _, g := range globs {
		if globMatchesSuffix(g, name) {
			return true
		}
	}
	return false
}

// childPath is the entry name inside dir as grep prints it: dir "" is the
// working directory searched by -r with no operand, whose files print
// without "./"; a dir given with a trailing slash keeps just the one.
func childPath(dir, name string) string {
	switch {
	case dir == "":
		return name
	case strings.HasSuffix(dir, "/"):
		return dir + name
	}
	return dir + "/" + name
}

// fsName is a directory as the file system is asked for it: "" is ".".
func fsName(dir string) string {
	if dir == "" {
		return "."
	}
	return dir
}

// nextRuneStart is the position just past the character at pos in line,
// so a search for the next whole word never starts inside a character.
func nextRuneStart(line []byte, pos int) int {
	if pos >= len(line) {
		return pos + 1
	}
	_, size := utf8.DecodeRune(line[pos:])
	return pos + size
}
