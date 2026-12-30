// SPDX-License-Identifier: MIT

package board

import (
	"errors"
	"strings"
	"testing"
)

// plan is the port's stand-in: the cards it has, and what it was asked to write.
type plan struct {
	cards   []Card
	changes []Change
	added   []Addition
	fail    error
}

func (p *plan) Cards() ([]Card, error) { return p.cards, p.fail }

func (p *plan) Change(c Change) error {
	p.changes = append(p.changes, c)
	return p.fail
}

func (p *plan) Add(a Addition) (string, error) {
	p.added = append(p.added, a)
	return a.Parent + ".9", p.fail
}

func newBoard() (*plan, Service) {
	p := &plan{cards: []Card{
		{ID: "A1.1", Status: "done", Column: Done, Finished: "2026-12-01", Evidence: "abc"},
		{ID: "A1.2", Status: "done", Column: Done, Finished: "2026-12-20", Evidence: "def"},
		{ID: "A1.3", Status: "doing", Column: Progress, Started: "2026-12-21"},
		{ID: "A1.4", Status: "blocked", Column: Progress, Started: "2026-12-22"},
		{ID: "A1.5", Status: "todo", Column: Todo},
		{ID: "A1.6", Status: "todo", Column: Todo, Ready: true},
		{ID: "A1.7", Status: "later", Column: Backlog},
		{ID: "A1.8", Status: "dropped"},
		{ID: "A1.9", Status: "review", Column: Review},
	}}
	return p, New(p)
}

func TestViewPutsEveryCardOnItsColumn(t *testing.T) {
	_, b := newBoard()
	v, err := b.View(1)
	if err != nil || len(v.Columns) != 5 {
		t.Fatalf("view: %v, %d columns", err, len(v.Columns))
	}
	want := map[string]string{Backlog: "A1.7", Todo: "A1.6 A1.5", Progress: "A1.4 A1.3", Review: "A1.9", Done: "A1.2"}
	for _, c := range v.Columns {
		if got := ids(c.Cards); got != want[c.Key] {
			t.Errorf("%s: %q, want %q", c.Key, got, want[c.Key])
		}
	}
	if v.Columns[4].Hidden != 1 || v.Columns[0].Hidden != 0 {
		t.Errorf("done shows its newest and counts the rest: %d hidden", v.Columns[4].Hidden)
	}
	if v, _ = b.View(0); len(v.Columns[4].Cards) != 2 {
		t.Error("no limit lists every done card")
	}
}

func TestViewAndCardWithoutAPlan(t *testing.T) {
	p, b := newBoard()
	p.fail = errors.New("unreadable")
	if _, err := b.View(0); err == nil {
		t.Error("a plan that cannot be read is no empty board")
	}
	if _, err := b.Card("A1.1"); err == nil {
		t.Error("nor a card")
	}
	p.fail = nil
	if _, err := b.Card("Z9"); !errors.Is(err, ErrNoCard) {
		t.Errorf("a card the plan has not: %v", err)
	}
}

func TestMoveWritesTheColumnsStatus(t *testing.T) {
	p, b := newBoard()
	if err := b.Move(Move{ID: "A1.5", Column: Progress, By: "matt"}); err != nil {
		t.Fatal(err)
	}
	got := p.changes[0]
	if got.ID != "A1.5" || got.Status != "doing" || got.Note != "moved from To do to In progress on the board by matt" || got.Evidence != "" {
		t.Errorf("change = %+v", got)
	}
	if err := b.Move(Move{ID: "A1.9", Column: Done, By: "matt"}); err != nil || p.changes[1].Evidence != "moved to Done on the board by matt" {
		t.Errorf("done with no evidence takes the move as its evidence: %+v %v", p.changes[1], err)
	}
	if err := b.Move(Move{ID: "A1.1", Column: Review, By: "matt"}); err != nil || p.changes[2].Status != "review" || p.changes[2].Evidence != "" {
		t.Errorf("a card may come back from Done: %+v %v", p.changes[2], err)
	}
	if err := b.Move(Move{ID: "A1.8", Column: Todo, By: "claude"}); err != nil || !strings.HasPrefix(p.changes[3].Note, "moved from no column to To do") {
		t.Errorf("a dropped card may be taken up again: %+v %v", p.changes[3], err)
	}
}

func TestMoveRefusals(t *testing.T) {
	p, b := newBoard()
	if err := b.Move(Move{ID: "A1.4", Column: Progress, By: "matt"}); err != nil || len(p.changes) != 0 {
		t.Errorf("a blocked card dropped on its own column stays blocked: %v, %d changes", err, len(p.changes))
	}
	for name, m := range map[string]Move{"no column": {ID: "A1.5", Column: "dropped", By: "matt"}, "nobody": {ID: "A1.5", Column: Done},
		"no card": {ID: "Z9", Column: Done, By: "matt"}} {
		if err := b.Move(m); err == nil {
			t.Errorf("%s: moved", name)
		}
	}
	if len(p.changes) != 0 {
		t.Errorf("a refused move wrote %d changes", len(p.changes))
	}
}

func TestEdit(t *testing.T) {
	p, b := newBoard()
	if err := b.Edit(Edit{ID: "A1.5", Title: " A new title ", Owner: "matt", Note: "as agreed", By: "matt"}); err != nil {
		t.Fatal(err)
	}
	got := p.changes[0]
	if got.Title != "A new title" || got.Owner != "matt" || got.Note != "title, owner changed on the board by matt: as agreed" || got.Status != "" {
		t.Errorf("change = %+v", got)
	}
	if err := b.Edit(Edit{ID: "A1.5", Note: "only words", By: "claude"}); err != nil || p.changes[1].Note != "only words (claude, on the board)" {
		t.Errorf("a note alone: %+v %v", p.changes[1], err)
	}
	if err := b.Edit(Edit{ID: "A1.5", By: "matt"}); err != nil || len(p.changes) != 2 {
		t.Errorf("an edit of nothing writes nothing: %v, %d changes", err, len(p.changes))
	}
	long := strings.Repeat("x", maxText+1)
	for name, e := range map[string]Edit{"nobody": {ID: "A1.5", Title: "t"}, "no card": {ID: "Z9", Title: "t", By: "matt"},
		"long title": {ID: "A1.5", Title: long, By: "matt"}, "long done_when": {ID: "A1.5", DoneWhen: long, By: "matt"},
		"long note": {ID: "A1.5", Note: long, By: "matt"}} {
		if err := b.Edit(e); err == nil {
			t.Errorf("%s: edited", name)
		}
	}
	if len(p.changes) != 2 {
		t.Errorf("a refused edit wrote: %d changes", len(p.changes))
	}
}

func TestAdd(t *testing.T) {
	p, b := newBoard()
	id, err := b.Add(NewCard{Parent: "A1", Title: " Sound in the browser ", DoneWhen: "it plays", Owner: "claude", Size: "M", Column: Backlog, By: "matt"})
	if err != nil || id != "A1.9" {
		t.Fatalf("add: %q %v", id, err)
	}
	got := p.added[0]
	if got.Title != "Sound in the browser" || got.Status != "later" || got.Note != "added on the board by matt" || got.Parent != "A1" {
		t.Errorf("addition = %+v", got)
	}
	for name, n := range map[string]NewCard{"no title": {Parent: "A1", Title: "  ", Column: Todo, By: "matt"},
		"no column": {Parent: "A1", Title: "t", Column: "x", By: "matt"}, "nobody": {Parent: "A1", Title: "t", Column: Todo},
		"long":           {Parent: "A1", Title: strings.Repeat("x", maxText+1), Column: Todo, By: "matt"},
		"long done_when": {Parent: "A1", Title: "t", DoneWhen: strings.Repeat("x", maxText+1), Column: Todo, By: "matt"}} {
		if _, err := b.Add(n); err == nil {
			t.Errorf("%s: added", name)
		}
	}
	if len(p.added) != 1 {
		t.Errorf("a refused card was added: %d", len(p.added))
	}
}
