// SPDX-License-Identifier: MIT

package board

// The columns' keys, left to right.
const (
	Backlog  = "backlog"
	Todo     = "todo"
	Progress = "progress"
	Review   = "review"
	Done     = "done"
)

// Card is one row of the plan that carries a status of its own: a subtask or a gate.
type Card struct {
	ID       string   `json:"id"`
	Kind     string   `json:"kind"`
	Parent   string   `json:"parent"`
	Track    string   `json:"track"`
	Title    string   `json:"title"`
	DoneWhen string   `json:"done_when"`
	Owner    string   `json:"owner"`
	Size     string   `json:"size"`
	Status   string   `json:"status"`
	Column   string   `json:"column"` // "" for a dropped row: on no column
	Started  string   `json:"started"`
	Finished string   `json:"finished"`
	Evidence string   `json:"evidence"`
	Deps     []string `json:"depends_on"`
	Unmet    []string `json:"unmet_deps"`
	Notes    []string `json:"notes"` // oldest first, each "YYYY-MM-DD: text"
	Ready    bool     `json:"ready"`
	// Waiting: what of this card waits for the reviewer's decision. A card
	// with any lies on Review whatever its status, until it is decided.
	Waiting []Ask `json:"waiting"`
}

// Ask is one document or question put before the reviewer.
type Ask struct {
	Text string `json:"text"` // the document's path, or "a question"
	Href string `json:"href"` // its review page
}

// Column is one column with its cards in the order they are shown.
type Column struct {
	Key    string
	Title  string
	Cards  []Card
	Hidden int // cards of the column that are not listed (Done shows its newest)
}

// View is the whole board.
type View struct {
	Columns []Column
}

// Move puts a card on another column.
type Move struct {
	ID     string
	Column string
	By     string
}

// Edit changes what a card says; empty fields stay. Note is added to its notes.
type Edit struct {
	ID       string
	Title    string
	DoneWhen string
	Owner    string
	Size     string
	Note     string
	By       string
}

// NewCard is a card to be made under a task.
type NewCard struct {
	Parent   string
	Title    string
	DoneWhen string
	Deps     string
	Owner    string
	Size     string
	Column   string
	By       string
}

// Change is what the plan is asked to write for a card that is there.
type Change struct {
	ID       string
	Status   string
	Evidence string
	Title    string
	DoneWhen string
	Owner    string
	Size     string
	Note     string
}

// Addition is what the plan is asked to write for a new card.
type Addition struct {
	Parent   string
	Title    string
	DoneWhen string
	Deps     string
	Owner    string
	Size     string
	Status   string
	Note     string
}
