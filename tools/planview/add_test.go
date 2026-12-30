// SPDX-License-Identifier: MIT

package main

import (
	"errors"
	"strings"
	"testing"
)

const addPlan = `id,kind,parent,title,done_when,depends_on,owner,size,status,started,finished,evidence,notes
K,track,,Kernel,,,,,,,,,
K2,task,K,Areas,,,,,,,,,
K2.1,sub,K2,One,,,claude,S,done,2026-12-01,2026-12-02,abc,
K2.7,sub,K2,Seven,,,claude,S,todo,,,,
K3,task,K,Locks,,,,,,,,,
K3.1,sub,K3,First,,,claude,S,todo,,,,
`

func TestAddGivesTheNextNumberAndThePlaceAfterItsSiblings(t *testing.T) {
	out, id, err := applyAdd([]byte(addPlan), NewCard{Parent: "K2", Title: ` A card, with a comma and a "quote" `, DoneWhen: "seen",
		Deps: "K2.1", Owner: "matt", Size: "M", Note: "added on the board by matt", Today: "2026-12-29"})
	if err != nil || id != "K2.8" {
		t.Fatalf("add: %q %v", id, err)
	}
	lines := strings.Split(strings.TrimSpace(string(out)), "\n")
	if !strings.HasPrefix(lines[5], "K2.8,sub,K2,") || !strings.HasPrefix(lines[6], "K3,task") {
		t.Fatalf("the card is not after its task's last child:\n%s", out)
	}
	p := Parse(out, []string{"claude", "matt", "both"})
	if len(p.Errors) != 0 {
		t.Fatalf("the plan no longer validates: %v", p.Errors)
	}
	r := p.ByID["K2.8"]
	if r.Title != `A card, with a comma and a "quote"` || r.Status != "todo" || r.Owner != "matt" || r.Notes != "2026-12-29: added on the board by matt" ||
		len(r.Deps) != 1 || r.Started != "" {
		t.Errorf("row = %+v", r)
	}
}

func TestAddUnderATaskWithNoCardsAndInProgress(t *testing.T) {
	plan := addPlan + "K4,task,K,Empty,,,,,,,,,\n"
	out, id, err := applyAdd([]byte(plan), NewCard{Parent: "K4", Title: "First", Owner: "claude", Size: "S", Status: "doing", Today: "2026-12-29"})
	if err != nil || id != "K4.1" {
		t.Fatalf("add: %q %v", id, err)
	}
	if r := Parse(out, []string{"claude"}).ByID["K4.1"]; r == nil || r.Started != "2026-12-29" || r.Status != "doing" {
		t.Errorf("a card that begins in progress is dated: %+v", r)
	}
}

func TestAddRefusals(t *testing.T) {
	for name, c := range map[string]NewCard{
		"a track is no task": {Parent: "K", Title: "t", Today: "2026-12-29"},
		"a card is no task":  {Parent: "K2.1", Title: "t", Today: "2026-12-29"},
		"no such task":       {Parent: "Z9", Title: "t", Today: "2026-12-29"},
		"no title":           {Parent: "K2", Title: "   ", Today: "2026-12-29"},
		"no date":            {Parent: "K2", Title: "t"},
	} {
		if _, _, err := applyAdd([]byte(addPlan), c); !errors.Is(err, errUpdate) {
			t.Errorf("%s: %v", name, err)
		}
	}
	if _, _, err := applyAdd([]byte("a,\"b\n"), NewCard{Parent: "K2", Title: "t", Today: "2026-12-29"}); err == nil {
		t.Error("a plan that is no CSV was added to")
	}
}

func TestUpdateChangesWhatACardSays(t *testing.T) {
	out, err := applyUpdate([]byte(addPlan), Update{ID: "K2.7", Title: "Seven, renamed", DoneWhen: "it is", Owner: "both", Size: "L",
		Status: "review", Note: "title changed", Today: "2026-12-29"})
	if err != nil {
		t.Fatal(err)
	}
	p := Parse(out, []string{"claude", "matt", "both"})
	r := p.ByID["K2.7"]
	if len(p.Errors) != 0 || r.Title != "Seven, renamed" || r.DoneWhen != "it is" || r.Owner != "both" || r.Size != "L" || r.Status != "review" {
		t.Errorf("row = %+v, errors %v", r, p.Errors)
	}
	if p.Counts.Review != 1 || p.Counts.Active() != 3 {
		t.Errorf("a card in review counts as active and not as done: %+v", p.Counts)
	}
}
