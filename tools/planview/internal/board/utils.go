// SPDX-License-Identifier: MIT

package board

import (
	"sort"
	"strings"
)

const maxText = 4000

// columnOrder is the board, left to right, with the titles it shows.
var columnOrder = []Column{
	{Key: Backlog, Title: "Backlog"},
	{Key: Todo, Title: "To do"},
	{Key: Progress, Title: "In progress"},
	{Key: Review, Title: "Review"},
	{Key: Done, Title: "Done"},
}

// ColumnOf is the column a status lies on: a blocked row is still in
// progress (the card says it is blocked), a dropped one is on none.
func ColumnOf(status string) string {
	switch status {
	case "later":
		return Backlog
	case "todo":
		return Todo
	case "doing", "blocked":
		return Progress
	case "review":
		return Review
	case "done":
		return Done
	default:
		return ""
	}
}

// Place is the column a card lies on: its status's, or Review while something
// of work in progress waits for the reviewer (the reviewer's column is
// everything that waits for them: Matt, 2026-12-29). A card that was put on
// To do or Backlog stays there whatever was once asked of it: that is where
// its work stands (Matt, the same day: such cards "should not be in review").
func Place(status string, waiting int) string {
	column := ColumnOf(status)
	if waiting > 0 && column == Progress {
		return Review
	}
	return column
}

// StatusOf is the status a card takes when it is put on a column; false for no column of the board.
func StatusOf(column string) (string, bool) {
	status := map[string]string{Backlog: "later", Todo: "todo", Progress: "doing", Review: "review", Done: "done"}[column]
	return status, status != ""
}

// TitleOf is the title the board shows for a column; "" for none.
func TitleOf(column string) string {
	for _, c := range columnOrder {
		if c.Key == column {
			return c.Title
		}
	}
	return ""
}

// SplitNotes turns a row's notes ("a | b") into its entries, oldest first.
func SplitNotes(notes string) []string {
	var out []string
	for _, n := range strings.Split(notes, " | ") {
		if n = strings.TrimSpace(n); n != "" {
			out = append(out, n)
		}
	}
	return out
}

// sortColumn puts a column's cards in the order they are shown: what is
// blocked or ready first where work is chosen, the newest first where it is
// finished, and the plan's own order otherwise (the sort is stable).
func sortColumn(key string, cards []Card) {
	less := map[string]func(a, b Card) bool{
		Todo:     func(a, b Card) bool { return a.Ready && !b.Ready },
		Progress: func(a, b Card) bool { return a.Started > b.Started },
		Review:   func(a, b Card) bool { return a.Started > b.Started },
		Done:     func(a, b Card) bool { return a.Finished > b.Finished },
	}[key]
	if less != nil {
		sort.SliceStable(cards, func(i, j int) bool { return less(cards[i], cards[j]) })
	}
}

// clean trims a text and refuses one that is too long.
func clean(text string) (string, error) {
	text = strings.TrimSpace(text)
	if len(text) > maxText {
		return "", ErrTooLong
	}
	return text, nil
}

// changedWords names the fields an edit changes, for its note: "title, owner".
func changedWords(e Edit) string {
	var words []string
	for _, f := range []struct{ name, value string }{{"title", e.Title}, {"done_when", e.DoneWhen}, {"owner", e.Owner}, {"size", e.Size}} {
		if f.value != "" {
			words = append(words, f.name)
		}
	}
	return strings.Join(words, ", ")
}
