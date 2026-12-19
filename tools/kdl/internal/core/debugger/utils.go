package debugger

import (
	"fmt"
	"strconv"
	"strings"
)

// maxCommand is the longest line the debugger takes: its buffer is 128 bytes,
// with a terminator, and it stops reading one short of that.
const maxCommand = 126

// textField is the field whose value is the rest of its line.
const textField = "text="

// ValidCommand reports whether the debugger's prompt can take command.
func ValidCommand(command string) bool {
	if command == "" || len(command) > maxCommand || strings.TrimSpace(command) != command {
		return false
	}
	for i := 0; i < len(command); i++ {
		if command[i] < 0x20 || command[i] > 0x7e {
			return false
		}
	}
	return true
}

// Printable replaces what must not reach a terminal or a log: the board is
// the thing being debugged, so its bytes are not trusted.
func Printable(s string) string {
	return strings.Map(func(r rune) rune {
		if r == '\t' || (r >= 0x20 && r < 0x7f) {
			return r
		}
		return '?'
	}, s)
}

// ParseRecord parses one line: an optional name, then key=value fields. A
// value with blanks is in double quotes; `text` takes the rest of the line.
func ParseRecord(line string) (Record, error) {
	r := Record{Line: Printable(line)}
	rest := r.Line
	if word, after, _ := strings.Cut(rest, " "); isKey(word) {
		r.Name, rest = word, after
	}
	for rest != "" {
		f, after, ok := nextField(rest)
		if !ok {
			return Record{}, fmt.Errorf("%w: %q", ErrNotRecord, r.Line)
		}
		r.Fields, rest = append(r.Fields, f), after
	}
	if len(r.Fields) == 0 {
		return Record{}, fmt.Errorf("%w: %q", ErrNotRecord, r.Line)
	}
	return r, nil
}

// nextField takes one key=value off the front of s.
func nextField(s string) (f Field, rest string, ok bool) {
	if strings.HasPrefix(s, textField) {
		return Field{Key: "text", Value: s[len(textField):]}, "", true
	}
	key, after, found := strings.Cut(s, "=")
	if !found || !isKey(key) {
		return Field{}, "", false
	}
	if !strings.HasPrefix(after, `"`) {
		value, rest, _ := strings.Cut(after, " ")
		return Field{Key: key, Value: value}, rest, value != "" && !strings.Contains(value, `"`)
	}
	value, rest, closed := strings.Cut(after[1:], `"`)
	return Field{Key: key, Value: value}, strings.TrimPrefix(rest, " "), closed && (rest == "" || rest[0] == ' ')
}

// isKey reports whether s is a name of the debugger's: [a-z0-9_]+.
func isKey(s string) bool {
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c < 'a' || c > 'z') && (c < '0' || c > '9') && c != '_' {
			return false
		}
	}
	return s != ""
}

// parseLines parses every line of text that is not empty.
func parseLines(text string) ([]Record, error) {
	var records []Record
	for line := range strings.SplitSeq(text, "\n") {
		if line == "" {
			continue
		}
		r, err := ParseRecord(line)
		if err != nil {
			return nil, err
		}
		records = append(records, r)
	}
	return records, nil
}

// parseRC parses the number of a KDL_END line.
func parseRC(s string) (int, error) {
	rc, err := strconv.ParseInt(s, 10, 32)
	if err != nil {
		return 0, fmt.Errorf("%w: rc=%q", ErrTrailer, Printable(s))
	}
	return int(rc), nil
}

// clean drops what a serial line adds: carriage returns, and the NULs an
// idle UART leaves.
func clean(p []byte) string {
	return strings.NewReplacer("\r", "", "\x00", "").Replace(string(p))
}
