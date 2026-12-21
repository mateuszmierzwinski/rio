// SPDX-License-Identifier: MIT

package review

import (
	"bytes"
	"crypto/sha256"
	"encoding/csv"
	"encoding/hex"
	"fmt"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

// maxText bounds a comment: it goes into a file kept in git and on a page.
const maxText = 4000

// shortSHA is how many digits a person is shown.
const shortSHA = 8

// LogHeader is the first line of the log.
var LogHeader = []string{"time", "row", "event", "doc", "sha256", "by", "text"}

// SHA returns the SHA-256 of data in hexadecimal.
func SHA(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

// Short is a SHA as a person is shown it.
func Short(sha string) string {
	if len(sha) < shortSHA {
		return sha
	}
	return sha[:shortSHA]
}

// FormatEntry writes e as one line of the log.
func FormatEntry(e Entry) ([]byte, error) {
	var b bytes.Buffer
	w := csv.NewWriter(&b)
	err := w.Write([]string{e.Time.UTC().Format(time.RFC3339), e.Row, string(e.Event), e.Doc, e.SHA, e.By, e.Text})
	w.Flush()
	if err == nil {
		err = w.Error()
	}
	return b.Bytes(), err
}

// ParseLog reads a whole log. A line it does not understand is an error, not
// skipped: a lost decision must be noticed.
func ParseLog(data []byte) ([]Entry, error) {
	if len(bytes.TrimSpace(data)) == 0 {
		return nil, nil
	}
	r := csv.NewReader(bytes.NewReader(data))
	r.FieldsPerRecord = len(LogHeader)
	records, err := r.ReadAll()
	if err != nil {
		return nil, fmt.Errorf("%w: %w", ErrBadLog, err)
	}
	if strings.Join(records[0], ",") != strings.Join(LogHeader, ",") {
		return nil, fmt.Errorf("%w: the first line must be %s", ErrBadLog, strings.Join(LogHeader, ","))
	}
	entries := make([]Entry, 0, len(records)-1)
	for i, rec := range records[1:] {
		at, err := time.Parse(time.RFC3339, rec[0])
		if err != nil || !knownEvent(Event(rec[2])) {
			return nil, fmt.Errorf("%w: entry %d", ErrBadLog, i+1)
		}
		entries = append(entries, Entry{at, rec[1], Event(rec[2]), rec[3], rec[4], rec[5], rec[6]})
	}
	return entries, nil
}

// opensItem reports whether an event puts an item before the reviewer.
func opensItem(e Event) bool {
	return e == EventRequest || e == EventAtBoard
}

func knownEvent(e Event) bool {
	switch e {
	case EventRequest, EventAtBoard, EventAttach, EventApprove, EventChanges, EventComment:
		return true
	}
	return false
}

// CleanText trims a comment and drops what does not belong in one: control
// characters other than a new line, and bytes that are not UTF-8.
func CleanText(s string) (string, error) {
	s = strings.ReplaceAll(strings.ToValidUTF8(s, "?"), "\r\n", "\n")
	s = strings.TrimSpace(strings.Map(func(r rune) rune {
		if unicode.IsControl(r) && r != '\n' {
			return -1
		}
		return r
	}, s))
	if utf8.RuneCountInString(s) > maxText {
		return "", ErrTooLong
	}
	return s, nil
}

// OneLine makes a comment fit a plan note: one line, and without the " | "
// that separates notes.
func OneLine(s string) string {
	return strings.ReplaceAll(strings.Join(strings.Fields(s), " "), " | ", " / ")
}
