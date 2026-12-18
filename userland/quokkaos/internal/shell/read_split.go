package shell

import "strings"

// readSplitter cuts a line read by `read` into fields for n variables.
// Escaped bytes never separate and are never trimmed.
type readSplitter struct {
	line []readChar
	ifs  string
	i    int
}

// splitRead returns exactly n values: the first n-1 fields, then the rest
// of the line — trailing IFS white space removed and, when the rest is a
// single field, its one trailing delimiter too.
func splitRead(line []readChar, ifs string, n int) []string {
	sp := &readSplitter{line: line, ifs: ifs}
	sp.skipWhite()
	out := make([]string, 0, n)
	for len(out) < n-1 {
		out = append(out, sp.field())
		sp.delimiter()
	}
	return append(out, sp.rest())
}

// isIFS reports whether the byte at i is an unescaped IFS byte.
func (sp *readSplitter) isIFS(i int) bool {
	return !sp.line[i].escaped && strings.IndexByte(sp.ifs, sp.line[i].c) >= 0
}

// isWhite reports whether the byte at i is unescaped IFS white space.
func (sp *readSplitter) isWhite(i int) bool { return sp.isIFS(i) && isIFSWhite(sp.line[i].c) }

// skipWhite moves past IFS white space.
func (sp *readSplitter) skipWhite() {
	for sp.i < len(sp.line) && sp.isWhite(sp.i) {
		sp.i++
	}
}

// field reads up to the next IFS byte.
func (sp *readSplitter) field() string {
	start := sp.i
	for sp.i < len(sp.line) && !sp.isIFS(sp.i) {
		sp.i++
	}
	return plainText(sp.line[start:sp.i])
}

// delimiter moves past one delimiter: white space, at most one other IFS
// byte, and white space after it.
func (sp *readSplitter) delimiter() {
	sp.skipWhite()
	if sp.i < len(sp.line) && sp.isIFS(sp.i) {
		sp.i++
		sp.skipWhite()
	}
}

// rest is the remainder for the last variable.
func (sp *readSplitter) rest() string {
	end := len(sp.line)
	for end > sp.i && sp.isWhite(end-1) {
		end--
	}
	if end > sp.i && sp.isIFS(end-1) && !sp.hasIFS(sp.i, end-1) {
		end--
	}
	return plainText(sp.line[sp.i:end])
}

// hasIFS reports whether an unescaped IFS byte lies in [from, to).
func (sp *readSplitter) hasIFS(from, to int) bool {
	for i := from; i < to; i++ {
		if sp.isIFS(i) {
			return true
		}
	}
	return false
}

// plainText is the bytes of read characters.
func plainText(chars []readChar) string {
	b := make([]byte, len(chars))
	for i, c := range chars {
		b[i] = c.c
	}
	return string(b)
}
