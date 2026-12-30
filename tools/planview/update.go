// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"encoding/csv"
	"errors"
	"fmt"
	"os"
	"path/filepath"
)

// Column positions of the fields an update may touch (Header order).
const (
	colID       = 0
	colKind     = 1
	colParent   = 2
	colTitle    = 3
	colDoneWhen = 4
	colDeps     = 5
	colOwner    = 6
	colSize     = 7
	colStatus   = 8
	colStarted  = 9
	colFinished = 10
	colEvidence = 11
	colNotes    = 12
)

// Update is one edit of one row: its status, the two dates, evidence and an
// appended note; and, since the plan became a board whose cards the reviewer
// and the agent both write (2026-12-29), its title, done_when, owner and
// size. Empty fields are left as they are.
type Update struct {
	ID       string
	Title    string
	DoneWhen string
	Owner    string
	Size     string
	Status   string
	Started  string
	Finished string
	Evidence string
	Note     string // appended as "<Today>: <Note>", never replacing earlier notes
	Today    string // YYYY-MM-DD, used for the note and for implied dates
}

// errUpdate wraps every refusal of applyUpdate.
var errUpdate = errors.New("planview: update refused")

// applyUpdate returns data with u applied, written back through encoding/csv
// so a field with a comma or a quote is quoted correctly. It refuses an
// unknown row, a non-workable row (tracks and tasks are computed), and a
// status the plan does not know; the caller validates the result.
func applyUpdate(data []byte, u Update) ([]byte, error) {
	records, err := csv.NewReader(bytes.NewReader(data)).ReadAll()
	if err != nil {
		return nil, err
	}
	row := findRow(records, u.ID)
	if row == nil {
		return nil, fmt.Errorf("%w: no row %q", errUpdate, u.ID)
	}
	if err := checkUpdate(row, u); err != nil {
		return nil, err
	}
	setFields(row, u)
	var out bytes.Buffer
	w := csv.NewWriter(&out)
	if err := w.WriteAll(records); err != nil {
		return nil, err
	}
	return out.Bytes(), nil
}

// findRow returns the record whose id is id, or nil.
func findRow(records [][]string, id string) []string {
	for _, r := range records[1:] {
		if len(r) > colID && r[colID] == id {
			return r
		}
	}
	return nil
}

// checkUpdate refuses edits the plan rules forbid.
func checkUpdate(row []string, u Update) error {
	if len(row) != len(Header) {
		return fmt.Errorf("%w: row %q has %d fields, want %d", errUpdate, u.ID, len(row), len(Header))
	}
	if row[colKind] != "sub" && row[colKind] != "gate" {
		return fmt.Errorf("%w: %q is a %s; only sub and gate rows carry status", errUpdate, u.ID, row[colKind])
	}
	if u.Status != "" && !contains(Statuses, u.Status) {
		return fmt.Errorf("%w: unknown status %q", errUpdate, u.Status)
	}
	if u.Note != "" && u.Today == "" {
		return fmt.Errorf("%w: a note needs a date", errUpdate)
	}
	return nil
}

// setFields writes u into row. Starting a row dates its start and finishing
// it dates its finish when no date was given (the rules ask for both).
func setFields(row []string, u Update) {
	if u.Status != "" {
		row[colStatus] = u.Status
	}
	setOr(row, colStarted, u.Started, u.Status == "doing" && row[colStarted] == "", u.Today)
	setOr(row, colFinished, u.Finished, u.Status == "done" && row[colFinished] == "", u.Today)
	if u.Evidence != "" {
		row[colEvidence] = u.Evidence
	}
	setOr(row, colTitle, u.Title, false, "")
	setOr(row, colDoneWhen, u.DoneWhen, false, "")
	setOr(row, colOwner, u.Owner, false, "")
	setOr(row, colSize, u.Size, false, "")
	if u.Note != "" {
		row[colNotes] = appendNote(row[colNotes], u.Today+": "+u.Note)
	}
}

// setOr sets row[col] to value, or to fallback when value is empty and use is true.
func setOr(row []string, col int, value string, use bool, fallback string) {
	switch {
	case value != "":
		row[col] = value
	case use && fallback != "":
		row[col] = fallback
	}
}

// appendNote joins a new dated note to the existing ones with " | ".
func appendNote(existing, note string) string {
	if existing == "" {
		return note
	}
	return existing + " | " + note
}

// runUpdate applies u to the plan at path and writes it back only when the
// result still validates without errors; it returns the exit status.
func runUpdate(path string, u Update, owners []string) int {
	if err := changePlan(path, owners, u); err != nil {
		fmt.Fprintln(os.Stderr, err)
		return 1
	}
	return runCheck(path, owners, false)
}

// writeAtomically replaces path with data through a temporary file beside it.
func writeAtomically(path string, data []byte) error {
	tmp, err := os.CreateTemp(filepath.Dir(path), ".devplan-*.csv")
	if err != nil {
		return err
	}
	if _, err := tmp.Write(data); err != nil {
		_ = tmp.Close()
		_ = os.Remove(tmp.Name())
		return err
	}
	if err := tmp.Close(); err != nil {
		_ = os.Remove(tmp.Name())
		return err
	}
	return os.Rename(tmp.Name(), path)
}
