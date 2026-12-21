// SPDX-License-Identifier: MIT

// Package review is planview's record of what was put before the reviewer and
// what they decided. It knows nothing of HTTP or of files: both are behind the
// ports below (CLAUDE.md Rule 1.2).
//
// The record is an append-only log kept in git beside the plan. A decision is
// tied to the exact bytes that were on the screen, by their SHA-256: when the
// document changes, the approval is of the old text and says so.
package review

import "time"

// Log keeps the entries.
type Log interface {
	// Read returns every entry, oldest first; none when there is no log yet.
	Read() ([]Entry, error)
	// Append adds one. The log may be written by two programs at once.
	Append(Entry) error
}

// Documents are the files of the repository that may be shown and attached.
type Documents interface {
	// Read returns the document at a path relative to the repository.
	// ErrNoDocument for one that is missing, of a kind or in a place that is
	// not for reading here, or too large.
	Read(path string) ([]byte, error)
	// Add stores an uploaded file for a row and returns its path. A name that
	// is taken gets a number; nothing is ever replaced.
	Add(row, name string, data []byte) (string, error)
	// List returns the paths that can be attached, sorted.
	List() ([]string, error)
}

// Notes puts a line into a row's notes in the plan.
type Notes interface {
	AddNote(row, note string) error
	// Has reports whether the plan has the row.
	Has(row string) bool
}

// Clock tells the time of an entry.
type Clock func() time.Time

// Service is what the page and the command line use.
type Service interface {
	// Items returns every document and question that was put before the
	// reviewer or attached, newest first, with what became of it.
	Items() ([]Item, error)
	// Request puts a document, a question, or both before the reviewer.
	Request(by, row, doc, text string) error
	// AtBoard puts a check before the reviewer that can only be made by hand
	// at the board (listening at a jack, unplugging a cable, looking at the
	// screen): it waits in a section of its own until they are back at it.
	AtBoard(by, row, doc, text string) error
	// Attach ties a document that is in the repository to a row.
	Attach(by, row, doc, text string) error
	// Upload stores a file and attaches it.
	Upload(by, row, name string, data []byte, text string) error
	// Decide records the reviewer's decision on what they were shown: shown is
	// the SHA-256 the page carried, ErrChanged when that is not the text now.
	Decide(d Decision) error
}
