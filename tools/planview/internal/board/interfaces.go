// SPDX-License-Identifier: MIT

// Package board is planview's kanban board (2026-12-29: the development
// panel as columns of cards that are dragged, opened and written by the
// reviewer and the agent alike). It decides which column a row lies on, what
// a move or an edit means for the plan, and in what order cards are shown.
// It knows nothing of HTTP or of the CSV: the plan is behind the port below
// (CLAUDE.md Rule 1.2).
package board

// Plan is the plan the cards are rows of.
type Plan interface {
	// Cards returns every row that carries a status, in the plan's order.
	Cards() ([]Card, error)
	// Change writes one card's change; the plan refuses what would leave it invalid.
	Change(Change) error
	// Add makes a new card and returns the id the plan gave it.
	Add(Addition) (string, error)
}

// Service is what the page and the command line use.
type Service interface {
	// View returns the columns; Done lists its `doneLimit` newest cards (0: all).
	View(doneLimit int) (View, error)
	// Card returns one card, on whatever column it lies, or ErrNoCard.
	Card(id string) (Card, error)
	// Move puts a card on another column: its status follows, with a note saying who moved it.
	Move(Move) error
	// Edit changes what a card says, with a note saying who and what.
	Edit(Edit) error
	// Add makes a card under a task and returns its id.
	Add(NewCard) (string, error)
}
