package lines

import "testing"

func TestTac(t *testing.T) {
	want(t, run(t, "tac", "a\nb\nc\n"), "c\nb\na\n", 0)
	want(t, run(t, "tac", "a\nb\nc"), "cb\na\n", 0)
	want(t, run(t, "tac", "a\nb\nc\n", "-b"), "\n\nc\nba", 0)
	want(t, run(t, "tac", "a:b:c", "-s", ":"), "cb:a:", 0)
	want(t, run(t, "tac", "a--b--", "--separator=--"), "b--a--", 0)
	want(t, run(t, "tac", ""), "", 0)
}

func TestTacRefusesAnEmptySeparator(t *testing.T) {
	r := run(t, "tac", "a", "-s", "")
	if r.Status != 1 || r.Err != "tac: separator cannot be empty\n" {
		t.Errorf("%+v", r)
	}
}
