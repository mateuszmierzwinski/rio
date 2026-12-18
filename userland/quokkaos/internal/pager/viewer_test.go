package pager

import (
	"strings"
	"testing"
)

func hundred() Document { return NewTextDocument("f.txt", numbered(100)) }

func TestFirstScreenAndStatus(t *testing.T) {
	frame := runLess(t, "", 10, 40, Options{}, hundred()).lastFrame()
	if frame[0] != "l1" || frame[8] != "l9" {
		t.Fatalf("rows: %q", frame)
	}
	if frame[9] != "f.txt lines 1-9/100 9%" {
		t.Fatalf("status: %q", frame[9])
	}
}

func TestMovementKeys(t *testing.T) {
	cases := map[string]string{
		" ": "l10", "f": "l10", "\x1b[6~": "l10", "j": "l2", "\r": "l2", "\x1b[B": "l2",
		"jjk": "l2", " b": "l1", "d": "l5", "dd u": "l14", "G": "l92", "Gg": "l1", "G\x1b[H": "l1",
		"\x1b[F": "l92", ">": "l92", "  ": "l19", "GG ": "l92", "k": "l1",
	}
	for keys, want := range cases {
		if top := runLess(t, keys, 10, 40, Options{}, hundred()).lastFrame()[0]; top != want {
			t.Errorf("%q: top %q, want %q", keys, top, want)
		}
	}
}

func TestEndIsMarked(t *testing.T) {
	frame := runLess(t, "G", 10, 40, Options{}, hundred()).lastFrame()
	if frame[8] != "l100" || !strings.HasSuffix(frame[9], "(END)") {
		t.Fatalf("%q", frame)
	}
	short := runLess(t, "", 10, 40, Options{}, NewTextDocument("s", "a\nb\n")).lastFrame()
	if short[2] != "~" || !strings.Contains(short[9], "(END)") {
		t.Fatalf("short: %q", short)
	}
}

func TestSearch(t *testing.T) {
	term := runLess(t, "/l5.\r", 10, 40, Options{}, hundred())
	if top := term.lastFrame()[0]; top != "l50" {
		t.Fatalf("/l5.: top %q", top)
	}
	if !strings.Contains(term.output(), highlightOn+"l50"+highlightOff) {
		t.Error("the match is not highlighted")
	}
	cases := map[string]string{
		"/l5.\rn": "l51", "/l5.\rnN": "l50", "G?l3\r": "l39", "/nothing\r": "l1",
		"/L5\r": "l1", "/l7\r/\r": "l70", "/l9\x1b": "l1", "/x\x7f\x7fj": "l2",
	}
	for keys, want := range cases {
		if top := runLess(t, keys, 10, 40, Options{}, hundred()).lastFrame()[0]; top != want {
			t.Errorf("%q: top %q, want %q", keys, top, want)
		}
	}
	if top := runLess(t, "/L5\r", 10, 40, Options{IgnoreCase: true}, hundred()).lastFrame()[0]; top != "l5" {
		t.Errorf("-i: %q", top)
	}
}

func TestSearchMessages(t *testing.T) {
	if s := runLess(t, "/nothing\r", 10, 40, Options{}, hundred()).lastFrame()[9]; s != "Pattern not found" {
		t.Errorf("%q", s)
	}
	if s := runLess(t, "n", 10, 40, Options{}, hundred()).lastFrame()[9]; s != "No previous regular expression" {
		t.Errorf("%q", s)
	}
	if out := runLess(t, "/[\r", 10, 40, Options{}, NewTextDocument("b", "a\nx[y\n")).output(); !strings.Contains(out, highlightOn+"["+highlightOff) {
		t.Errorf("an invalid expression is searched for as text: %q", out)
	}
}

func TestLongLinesWrapOrAreCut(t *testing.T) {
	doc := func() Document { return NewTextDocument("w", strings.Repeat("x", 25)+"\nnext\n") }
	frame := runLess(t, "", 6, 10, Options{}, doc()).lastFrame()
	if frame[0] != "xxxxxxxxxx" || frame[2] != "xxxxx" || frame[3] != "next" {
		t.Fatalf("wrapped: %q", frame)
	}
	frame = runLess(t, "", 6, 10, Options{Chop: true}, doc()).lastFrame()
	if frame[0] != "xxxxxxxxxx" || frame[1] != "next" {
		t.Fatalf("cut: %q", frame)
	}
}

func TestLineNumbers(t *testing.T) {
	frame := runLess(t, "", 5, 40, Options{LineNumbers: true}, hundred()).lastFrame()
	if frame[0] != "      1 l1" || frame[3] != "      4 l4" {
		t.Fatalf("%q", frame)
	}
}

func TestControlCharactersCannotReachTheTerminal(t *testing.T) {
	term := runLess(t, "", 5, 40, Options{}, NewTextDocument("x", "a\x1b[2Jb\x07\n"))
	if strings.Contains(term.output(), "\x1b[2J") || strings.Contains(term.output(), "\x07") {
		t.Fatalf("raw control bytes drawn: %q", term.output())
	}
	if row := term.lastFrame()[0]; row != "a^[[2Jb^G" {
		t.Fatalf("%q", row)
	}
}

func TestFilesSwitchWithColon(t *testing.T) {
	a, b := NewTextDocument("a", "first\n"), NewTextDocument("b", "second\n")
	frame := runLess(t, "", 5, 40, Options{}, a, b).lastFrame()
	if !strings.HasSuffix(frame[4], "(END) - Next: b") {
		t.Fatalf("%q", frame[4])
	}
	if row := runLess(t, ":n\r", 5, 40, Options{}, a, b).lastFrame()[0]; row != "second" {
		t.Fatalf(":n: %q", row)
	}
	if row := runLess(t, ":n\r:p\r", 5, 40, Options{}, a, b).lastFrame()[0]; row != "first" {
		t.Fatalf(":p: %q", row)
	}
	if s := runLess(t, ":p\r", 5, 40, Options{}, a, b).lastFrame()[4]; s != "No more files" {
		t.Fatalf(":p at the first: %q", s)
	}
	if s := runLess(t, ":x\r", 5, 40, Options{}, a, b).lastFrame()[4]; !strings.Contains(s, ":n next file") {
		t.Fatalf(":x: %q", s)
	}
}

// Every quit key ends Run with keys still to come.
func TestQuitKeys(t *testing.T) {
	for _, keys := range []string{"qj", "Qj", "\x03j", ":q\rj"} {
		if top := runLess(t, keys, 10, 40, Options{}, hundred()).lastFrame()[0]; top != "l1" {
			t.Errorf("%q went on to %q", keys, top)
		}
	}
}

func TestHelpReturnsToTheText(t *testing.T) {
	term := runLess(t, "hqj", 30, 80, Options{}, hundred())
	if !strings.Contains(term.output(), "Search forward") {
		t.Fatal("no help shown")
	}
	if top := term.lastFrame()[0]; top != "l2" {
		t.Fatalf("after help: %q", top)
	}
}

func TestInfoNamesTheFile(t *testing.T) {
	if s := runLess(t, "=", 10, 40, Options{}, hundred()).lastFrame()[9]; s != "f.txt (file 1 of 1) lines 1-9/100 9%" {
		t.Fatalf("%q", s)
	}
}
