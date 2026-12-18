package pager

import (
	"strings"
	"testing"
)

// runMore pages docs as more with keys on a rows x 40 screen.
func runMore(t *testing.T, keys string, rows int, docs ...Document) string {
	t.Helper()
	term := newFakeTerm(keys, rows, 40)
	if err := NewMore(term, docs).Run(); err != nil {
		t.Fatal(err)
	}
	return ansi.ReplaceAllString(term.output(), "")
}

func TestMorePrintsAScreenThenAsks(t *testing.T) {
	out := runMore(t, "q", 10, NewTextDocument("f", numbered(30)))
	if !strings.Contains(out, "l9\r\n") || strings.Contains(out, "l10\r\n") {
		t.Fatalf("first screen: %q", out)
	}
	if !strings.Contains(out, "--More--(30%)") {
		t.Fatalf("prompt: %q", out)
	}
}

func TestMoreKeys(t *testing.T) {
	cases := map[string][2]string{
		" q":  {"l18\r\n", "l19\r\n"},
		"\rq": {"l10\r\n", "l11\r\n"},
		"dq":  {"l13\r\n", "l14\r\n"},
		"xq":  {"l9\r\n", "l10\r\n"},
	}
	for keys, c := range cases {
		out := runMore(t, keys, 10, NewTextDocument("f", numbered(30)))
		if !strings.Contains(out, c[0]) || strings.Contains(out, c[1]) {
			t.Errorf("%q: want %q and not %q in %q", keys, c[0], c[1], out)
		}
	}
}

func TestMoreRunsToTheEndWithoutAskingAfterIt(t *testing.T) {
	out := runMore(t, "   ", 10, NewTextDocument("f", numbered(20)))
	if !strings.Contains(out, "l20\r\n") || strings.Count(out, "--More--") != 2 {
		t.Fatalf("%q", out)
	}
	if out := runMore(t, "", 10, NewTextDocument("f", numbered(3))); strings.Contains(out, "--More--") {
		t.Fatalf("a short text asked: %q", out)
	}
}

func TestMoreSearchSkipsAhead(t *testing.T) {
	out := runMore(t, "/l25\rq", 10, NewTextDocument("f", numbered(40)))
	if !strings.Contains(out, "...skipping") || !strings.Contains(out, "l25\r\n") || strings.Contains(out, "l24\r\n") {
		t.Fatalf("%q", out)
	}
	if out := runMore(t, "/zz\rq", 10, NewTextDocument("f", numbered(40))); !strings.Contains(out, "Pattern not found") {
		t.Fatalf("not found: %q", out)
	}
}

func TestMoreMessages(t *testing.T) {
	if out := runMore(t, "=q", 10, NewTextDocument("f", numbered(30))); !strings.Contains(out, "line 9") {
		t.Fatalf("=: %q", out)
	}
	if out := runMore(t, "hq", 10, NewTextDocument("f", numbered(30))); !strings.Contains(out, "Space: next page") {
		t.Fatalf("h: %q", out)
	}
}

func TestMoreHeadsEachFile(t *testing.T) {
	out := runMore(t, "", 20, NewTextDocument("a", "one\n"), NewTextDocument("b", "two\n"))
	if !strings.Contains(out, "::::::::::::::\r\na\r\n::::::::::::::\r\none") || !strings.Contains(out, "b\r\n::::::::::::::\r\ntwo") {
		t.Fatalf("%q", out)
	}
}

func TestMoreStopsWhenTheKeysEnd(t *testing.T) {
	if out := runMore(t, "", 5, NewTextDocument("f", numbered(30))); strings.Contains(out, "l10\r\n") {
		t.Fatalf("%q", out)
	}
}
