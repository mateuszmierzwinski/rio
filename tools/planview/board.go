// SPDX-License-Identifier: MIT

package main

import (
	"fmt"
	"os"
	"time"

	"mattmierzwinski.com/rio/tools/planview/internal/board"
)

// boardPlan is the board's plan: the CSV, read through the store and written
// through the same locked, validated path as every other change.
type boardPlan struct {
	cfg   config
	store *store
	today func() string
	// waiting lists what waits for the reviewer, by row; nil: nothing is asked (the command line).
	waiting func() map[string][]board.Ask
}

func newBoardPlan(cfg config, st *store, waiting func() map[string][]board.Ask) board.Plan {
	return &boardPlan{cfg: cfg, store: st, today: func() string { return time.Now().Format("2006-01-02") }, waiting: waiting}
}

func (b *boardPlan) Cards() ([]board.Card, error) {
	p, _, err := b.store.get()
	if err != nil {
		return nil, err
	}
	var asked map[string][]board.Ask
	if b.waiting != nil {
		asked = b.waiting()
	}
	var cards []board.Card
	for _, r := range p.Rows {
		if r.Workable() {
			c := cardOf(r)
			c.Waiting = asked[r.ID]
			c.Column = board.Place(r.Status, len(c.Waiting))
			cards = append(cards, c)
		}
	}
	return cards, nil
}

func cardOf(r *Row) board.Card {
	return board.Card{ID: r.ID, Kind: r.Kind, Parent: r.Parent, Track: r.Track, Title: r.Title, DoneWhen: r.DoneWhen,
		Owner: r.Owner, Size: r.Size, Status: r.Status, Column: board.ColumnOf(r.Status), Started: r.Started,
		Finished: r.Finished, Evidence: r.Evidence, Deps: r.Deps, Unmet: r.UnmetDeps, Notes: board.SplitNotes(r.Notes), Ready: r.Ready}
}

func (b *boardPlan) Change(c board.Change) error {
	return changePlan(b.cfg.csvPath, b.cfg.owners, Update{ID: c.ID, Status: c.Status, Evidence: c.Evidence, Title: c.Title,
		DoneWhen: c.DoneWhen, Owner: c.Owner, Size: c.Size, Note: c.Note, Today: b.today()})
}

func (b *boardPlan) Add(a board.Addition) (string, error) {
	return addToPlan(b.cfg.csvPath, b.cfg.owners, NewCard{Parent: a.Parent, Title: a.Title, DoneWhen: a.DoneWhen, Deps: a.Deps,
		Owner: a.Owner, Size: a.Size, Status: a.Status, Note: a.Note, Today: b.today()})
}

// runAdd adds a card from the command line and says the id it was given.
func runAdd(cfg config, by string, c board.NewCard) int {
	c.By = by
	id, err := board.New(newBoardPlan(cfg, &store{cfg: cfg}, nil)).Add(c)
	if err != nil {
		fmt.Fprintln(os.Stderr, "planview:", err)
		return 1
	}
	fmt.Println("planview: added", id)
	return runCheck(cfg.csvPath, cfg.owners, false)
}

// runMove puts a card on a column from the command line.
func runMove(cfg config, by, id, column string) int {
	if err := board.New(newBoardPlan(cfg, &store{cfg: cfg}, nil)).Move(board.Move{ID: id, Column: column, By: by}); err != nil {
		fmt.Fprintln(os.Stderr, "planview:", err)
		return 1
	}
	return runCheck(cfg.csvPath, cfg.owners, false)
}
