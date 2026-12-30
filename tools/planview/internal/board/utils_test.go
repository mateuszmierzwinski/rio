// SPDX-License-Identifier: MIT

package board

import (
	"errors"
	"strings"
	"testing"
)

func TestColumnsAndStatuses(t *testing.T) {
	for status, column := range map[string]string{"later": Backlog, "todo": Todo, "doing": Progress, "blocked": Progress,
		"review": Review, "done": Done, "dropped": "", "": "", "nonsense": ""} {
		if got := ColumnOf(status); got != column {
			t.Errorf("ColumnOf(%q) = %q, want %q", status, got, column)
		}
	}
	for column, status := range map[string]string{Backlog: "later", Todo: "todo", Progress: "doing", Review: "review", Done: "done"} {
		if got, ok := StatusOf(column); !ok || got != status {
			t.Errorf("StatusOf(%q) = %q %v, want %q", column, got, ok, status)
		}
	}
	if _, ok := StatusOf("dropped"); ok {
		t.Error("a card cannot be dragged onto a column the board does not have")
	}
	if TitleOf(Progress) != "In progress" || TitleOf("") != "" {
		t.Errorf("titles: %q %q", TitleOf(Progress), TitleOf(""))
	}
}

func TestPlace(t *testing.T) {
	for _, c := range []struct {
		status  string
		waiting int
		want    string
	}{{"doing", 0, Progress}, {"doing", 2, Review}, {"blocked", 1, Review}, {"todo", 1, Todo}, {"later", 1, Backlog}, {"done", 1, Done},
		{"dropped", 1, ""}, {"review", 0, Review}} {
		if got := Place(c.status, c.waiting); got != c.want {
			t.Errorf("Place(%q, %d) = %q, want %q", c.status, c.waiting, got, c.want)
		}
	}
}

func TestSplitNotes(t *testing.T) {
	got := SplitNotes("2026-12-01: one | 2026-12-02: two, with a comma |  ")
	if len(got) != 2 || got[1] != "2026-12-02: two, with a comma" {
		t.Fatalf("notes = %q", got)
	}
	if SplitNotes("") != nil {
		t.Fatal("no notes are no entries")
	}
}

func TestSortColumn(t *testing.T) {
	todo := []Card{{ID: "a"}, {ID: "b", Ready: true}, {ID: "c"}, {ID: "d", Ready: true}}
	sortColumn(Todo, todo)
	if ids(todo) != "b d a c" {
		t.Errorf("to do: ready first, the plan's order kept: %s", ids(todo))
	}
	done := []Card{{ID: "a", Finished: "2026-12-01"}, {ID: "b", Finished: "2026-12-20"}, {ID: "c", Finished: ""}}
	sortColumn(Done, done)
	if ids(done) != "b a c" {
		t.Errorf("done: the newest first: %s", ids(done))
	}
	backlog := []Card{{ID: "z"}, {ID: "a"}}
	sortColumn(Backlog, backlog)
	if ids(backlog) != "z a" {
		t.Errorf("backlog keeps the plan's order: %s", ids(backlog))
	}
}

func TestCleanAndChangedWords(t *testing.T) {
	if got, err := clean("  a title \n"); err != nil || got != "a title" {
		t.Errorf("clean = %q %v", got, err)
	}
	if _, err := clean(strings.Repeat("x", maxText+1)); !errors.Is(err, ErrTooLong) {
		t.Errorf("a text past the limit: %v", err)
	}
	if got := changedWords(Edit{Title: "t", Size: "L"}); got != "title, size" {
		t.Errorf("changed = %q", got)
	}
	if changedWords(Edit{Note: "only a note"}) != "" {
		t.Error("a note alone changes no field")
	}
}

func ids(cards []Card) string {
	var out []string
	for _, c := range cards {
		out = append(out, c.ID)
	}
	return strings.Join(out, " ")
}

func BenchmarkColumnOf(b *testing.B) {
	for b.Loop() {
		ColumnOf("blocked")
	}
}

func BenchmarkPlace(b *testing.B) {
	for b.Loop() {
		Place("doing", 1)
	}
}

func BenchmarkStatusOf(b *testing.B) {
	for b.Loop() {
		StatusOf(Review)
	}
}

func BenchmarkTitleOf(b *testing.B) {
	for b.Loop() {
		TitleOf(Done)
	}
}

func BenchmarkSplitNotes(b *testing.B) {
	for b.Loop() {
		SplitNotes("2026-12-01: one | 2026-12-02: two | 2026-12-03: three")
	}
}

func BenchmarkSortColumn(b *testing.B) {
	cards := make([]Card, 64)
	for b.Loop() {
		sortColumn(Done, cards)
	}
}

func BenchmarkClean(b *testing.B) {
	for b.Loop() {
		_, _ = clean("  a title  ")
	}
}

func BenchmarkChangedWords(b *testing.B) {
	for b.Loop() {
		changedWords(Edit{Title: "t", Owner: "matt"})
	}
}
