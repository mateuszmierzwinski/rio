package pager

import (
	"strings"
	"testing"
	"time"
)

// The pager's CVE class: a pager shows text an attacker may have written
// (a log, a downloaded file, a mail), on the user's terminal. Every escape
// a terminal acts on must reach the screen as text.

// hostileText is the escape sequences terminals have been attacked through:
// OSC 8 hyperlinks (less CVE-2022-46663, through -R), OSC 52 clipboard
// writes, OSC 0 titles, DCS, a cursor-move-and-erase, the 8-bit CSI, BEL,
// and a title report request that makes some terminals type an answer back.
var hostileText = strings.Join([]string{
	"\x1b]8;;http://evil.example/\x07click\x1b]8;;\x07",
	"\x1b]52;c;cm0gLXJmIH4K\x07",
	"\x1b]0;owned\x07",
	"\x1bP+q544e\x1b\\",
	"\x1b[2J\x1b[1;1Hfake prompt$ ",
	"\u009b2J",
	"\x1b[21t",
}, "\n") + "\n"

// rawEscape is any ESC or BEL that did not come from the pager's own
// drawing sequences, which are all CSI with digits and a final letter.
func rawEscape(out string) bool {
	cleaned := ansi.ReplaceAllString(out, "")
	return strings.ContainsAny(cleaned, "\x1b\x07\u009b")
}

func TestCVELessDrawsHostileEscapesAsText(t *testing.T) {
	for _, o := range []Options{{}, {Chop: true}, {LineNumbers: true}} {
		term := runLess(t, "G/owned\r", 10, 80, o, NewTextDocument("hostile", hostileText))
		if rawEscape(term.output()) {
			t.Fatalf("%+v: a raw escape reached the terminal: %q", o, term.output())
		}
		if strings.Contains(term.output(), "\x1b]") || strings.Contains(term.output(), "\x1b[21t") {
			t.Fatalf("%+v: OSC or a report request reached the terminal", o)
		}
	}
}

func TestCVEMoreDrawsHostileEscapesAsText(t *testing.T) {
	term := newFakeTerm("    ", 5, 80)
	if err := NewMore(term, []Document{NewTextDocument("hostile", hostileText)}).Run(); err != nil {
		t.Fatal(err)
	}
	if rawEscape(term.output()) {
		t.Fatalf("a raw escape reached the terminal: %q", term.output())
	}
}

// A file name is shown, never interpreted: less's LESSOPEN/LESSCLOSE
// injections (CVE-2024-32487, CVE-2022-48624) came from running a shell
// with the name in it, which this pager never does; the name is drawn
// through the same escaping as the text.
func TestCVEFileNamesAreShownAsText(t *testing.T) {
	name := "x\n$(touch /tmp/pwned)\x1b]0;t\x07"
	term := runLess(t, "=", 10, 80, Options{}, NewTextDocument(name, "a\n"))
	if rawEscape(term.output()) {
		t.Fatalf("the name's escape reached the terminal: %q", term.output())
	}
}

// A search pattern is a Go regular expression: linear time, so a
// catastrophic pattern over a long line cannot hang the pager (the ReDoS
// class).
func TestCVESearchCannotBacktrackForever(t *testing.T) {
	line := strings.Repeat("a", 50000) + "!"
	done := make(chan struct{})
	go func() {
		runLess(t, "/(a+)+$x\r", 10, 80, Options{}, NewTextDocument("redos", line+"\n"))
		close(done)
	}()
	select {
	case <-done:
	case <-time.After(10 * time.Second):
		t.Fatal("a pathological pattern hung the search")
	}
}

// One line with no newline (a binary file, a minified bundle) is held in
// pieces of maxLineBytes, so drawing a screen never lays out the whole
// input.
func TestCVEAHugeLineIsBounded(t *testing.T) {
	d := NewDocument("huge", strings.NewReader(strings.Repeat("\x1b", 3*maxLineBytes)))
	waitDone(t, d)
	for i := 0; i < d.Lines(); i++ {
		if len(d.Line(i)) > maxLineBytes {
			t.Fatalf("line %d holds %d bytes", i, len(d.Line(i)))
		}
	}
	term := runLess(t, "", 10, 80, Options{Chop: true}, d)
	if rawEscape(term.output()) {
		t.Fatal("a raw escape reached the terminal")
	}
}
