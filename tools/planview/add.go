// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"encoding/csv"
	"fmt"
	"strconv"
	"strings"
)

// NewCard is a row to be added to the plan: a subtask of a task. Its id is
// the plan's to give.
type NewCard struct {
	Parent   string // the task it belongs to
	Title    string
	DoneWhen string
	Deps     string // ids separated by spaces, as the CSV keeps them
	Owner    string
	Size     string
	Status   string // empty: it begins on the To do column
	Note     string // why it was added, and on whose word
	Today    string // YYYY-MM-DD
}

// applyAdd returns data with c added as the last subtask of its task, and the
// id it was given: the task's id, a point, and the number after the highest
// one there. The caller validates the result.
func applyAdd(data []byte, c NewCard) ([]byte, string, error) {
	records, err := csv.NewReader(bytes.NewReader(data)).ReadAll()
	if err != nil {
		return nil, "", err
	}
	parent := findRow(records, c.Parent)
	if parent == nil || parent[colKind] != "task" {
		return nil, "", fmt.Errorf("%w: %q is not a task to add a card to", errUpdate, c.Parent)
	}
	if strings.TrimSpace(c.Title) == "" || c.Today == "" {
		return nil, "", fmt.Errorf("%w: a card needs a title and a date", errUpdate)
	}
	id := c.Parent + "." + strconv.Itoa(highestNumber(records, c.Parent)+1)
	records = insertAfter(records, lastOf(records, c.Parent), recordOf(id, c))
	var out bytes.Buffer
	if err := csv.NewWriter(&out).WriteAll(records); err != nil {
		return nil, "", err
	}
	return out.Bytes(), id, nil
}

// highestNumber is the largest n among the rows named "<parent>.<n>".
func highestNumber(records [][]string, parent string) int {
	highest := 0
	for _, r := range records[1:] {
		rest, found := strings.CutPrefix(r[colID], parent+".")
		if n, err := strconv.Atoi(rest); found && err == nil && n > highest {
			highest = n
		}
	}
	return highest
}

// lastOf is the index of the last row that is the parent or one of its children.
func lastOf(records [][]string, parent string) int {
	last := 0
	for i, r := range records {
		if i > 0 && (r[colID] == parent || r[colParent] == parent) {
			last = i
		}
	}
	return last
}

func insertAfter(records [][]string, at int, row []string) [][]string {
	out := make([][]string, 0, len(records)+1)
	out = append(out, records[:at+1]...)
	out = append(out, row)
	return append(out, records[at+1:]...)
}

// recordOf is the card as a CSV record, started when it begins in progress.
func recordOf(id string, c NewCard) []string {
	row := make([]string, len(Header))
	row[colID], row[colKind], row[colParent] = id, "sub", c.Parent
	row[colTitle], row[colDoneWhen], row[colDeps] = strings.TrimSpace(c.Title), strings.TrimSpace(c.DoneWhen), strings.TrimSpace(c.Deps)
	row[colOwner], row[colSize], row[colStatus] = c.Owner, c.Size, c.Status
	if c.Status == "" {
		row[colStatus] = "todo"
	}
	if c.Status == "doing" {
		row[colStarted] = c.Today
	}
	if c.Note != "" {
		row[colNotes] = c.Today + ": " + c.Note
	}
	return row
}
