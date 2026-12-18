package lineedit

import (
	"errors"
	"io"
	"strings"
	"testing"
)

// fixedCompleter completes the word before the cursor from a fixed list.
type fixedCompleter struct{ words []string }

func (f fixedCompleter) Complete(line []rune, cursor int) (int, []string) {
	start := cursor
	for start > 0 && line[start-1] != ' ' {
		start--
	}
	word := string(line[start:cursor])
	var out []string
	for _, w := range f.words {
		if strings.HasPrefix(w, word) {
			out = append(out, w)
		}
	}
	return start, out
}

// typeLine runs one ReadLine over typed keys.
func typeLine(t *testing.T, typed string, c Completer, history ...string) (string, string, error) {
	t.Helper()
	var out strings.Builder
	e := New(strings.NewReader(typed), &out, c, func() int { return 40 })
	for _, h := range history {
		e.AddHistory(h)
	}
	line, err := e.ReadLine("$ ")
	return line, out.String(), err
}

func TestTypingAndEnter(t *testing.T) {
	line, out, err := typeLine(t, "echo hi\r", nil)
	if line != "echo hi" || err != nil || !strings.HasPrefix(out, "$ ") || !strings.HasSuffix(out, "\n") {
		t.Fatalf("%q %v %q", line, err, out)
	}
}

func TestEditingKeys(t *testing.T) {
	cases := map[string]string{
		"abc\x7f\r":                 "ab",   // backspace
		"abc\x1b[D\x1b[D\x1b[3~\r":  "ac",   // left, left, delete
		"bc\x01a\r":                 "abc",  // ^A then insert
		"abc\x01\x05d\r":            "abcd", // ^A ^E
		"abc def\x17\r":             "abc ", // ^W
		"abc def\x01\x06\x06\x0b\r": "ab",   // ^A ^F ^F ^K
		"abc def\x1b[D\x15\r":       "f",    // ^U before the cursor
		"x\x1bOD\x1b[1~y\r":         "yx",   // ESC O D, ESC [ 1 ~
		"ą€\x7f\r":                  "ą",    // UTF-8 runes
		"a\x00\x1bZb\x1b[99X\r":     "ab",   // unknown keys ignored
	}
	for typed, want := range cases {
		if line, _, err := typeLine(t, typed, nil); line != want || err != nil {
			t.Errorf("%q: got %q %v, want %q", typed, line, err, want)
		}
	}
}

func TestInterruptAndEOF(t *testing.T) {
	if _, out, err := typeLine(t, "abc\x03", nil); !errors.Is(err, ErrInterrupted) || !strings.Contains(out, "^C") {
		t.Fatalf("^C: %v %q", err, out)
	}
	if _, _, err := typeLine(t, "\x04", nil); !errors.Is(err, io.EOF) {
		t.Fatalf("^D on empty: %v", err)
	}
	if line, _, err := typeLine(t, "ab\x01\x04\r", nil); line != "b" || err != nil {
		t.Fatalf("^D mid-line deletes: %q %v", line, err)
	}
	if _, _, err := typeLine(t, "abc", nil); !errors.Is(err, io.EOF) {
		t.Fatalf("end of input: %v", err)
	}
}

func TestHistoryKeepsTheDraft(t *testing.T) {
	line, _, _ := typeLine(t, "dr\x1b[A\x1b[A\r", nil, "one", "two")
	if line != "one" {
		t.Fatalf("up up = %q", line)
	}
	line, _, _ = typeLine(t, "dr\x1b[A\x1b[B\r", nil, "one")
	if line != "dr" {
		t.Fatalf("up down = %q, want the draft back", line)
	}
	line, _, _ = typeLine(t, "\x1b[A\x1b[A\x1b[A\x1b[B\x1b[B\x1b[B\r", nil, "one")
	if line != "" {
		t.Fatalf("past both ends = %q", line)
	}
}

func TestAddHistorySkipsEmptyAndRepeats(t *testing.T) {
	e := New(strings.NewReader(""), io.Discard, nil, nil)
	for _, l := range []string{"", "a", "a", "b"} {
		e.AddHistory(l)
	}
	if len(e.history) != 2 {
		t.Fatalf("history %q", e.history)
	}
	for i := 0; i < historyMax+10; i++ {
		e.AddHistory(string(rune('a' + i%2)))
	}
	if len(e.history) != historyMax {
		t.Fatalf("history length %d", len(e.history))
	}
}

func TestTabCompletesOneCandidateWithASpace(t *testing.T) {
	c := fixedCompleter{words: []string{"uptime", "uname", "src/"}}
	if line, _, _ := typeLine(t, "upt\t\r", c); line != "uptime " {
		t.Fatalf("got %q", line)
	}
	if line, _, _ := typeLine(t, "ls sr\t\r", c); line != "ls src/" {
		t.Fatalf("directory: got %q", line)
	}
}

func TestTabNarrowsThenListsOnTheSecondPress(t *testing.T) {
	c := fixedCompleter{words: []string{"xfscheck", "xfsload"}}
	line, out, _ := typeLine(t, "x\t\r", c)
	if line != "xfs" {
		t.Fatalf("narrowed to %q", line)
	}
	if strings.Contains(out, "xfsload") {
		t.Fatal("listed on the first TAB")
	}
	line, out, _ = typeLine(t, "xfs\t\t\r", c)
	if line != "xfs" || !strings.Contains(out, "xfscheck  xfsload\n$ ") {
		t.Fatalf("second TAB: %q %q", line, out)
	}
}

func TestTabWithNothingRingsTheBell(t *testing.T) {
	_, out, _ := typeLine(t, "zz\t\r", fixedCompleter{words: []string{"a"}})
	if !strings.Contains(out, "\a") {
		t.Fatalf("%q", out)
	}
	if line, _, _ := typeLine(t, "zz\t\r", nil); line != "zz" {
		t.Fatalf("no completer: %q", line)
	}
}

func TestClearScreenRedrawsPromptAndLine(t *testing.T) {
	_, out, _ := typeLine(t, "ab\x0c\r", nil)
	if !strings.Contains(out, clearScreen+"$ ") {
		t.Fatalf("%q", out)
	}
}

func TestRedrawPutsTheCursorBack(t *testing.T) {
	_, out, _ := typeLine(t, "abc\x1b[D\x1b[D\r", nil)
	if !strings.Contains(out, "\r$ abc"+clearToEnd+"\x1b[2D") {
		t.Fatalf("%q", out)
	}
}
