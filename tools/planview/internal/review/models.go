// SPDX-License-Identifier: MIT

package review

import "time"

// Event is what an entry records.
type Event string

// The events of the log.
const (
	EventRequest Event = "request" // put before the reviewer
	EventAtBoard Event = "atboard" // put before the reviewer, to be checked by hand at the board
	EventAttach  Event = "attach"  // tied to the row, nothing asked
	EventApprove Event = "approve"
	EventChanges Event = "changes" // not like this: the comment says what
	EventComment Event = "comment" // said, nothing decided
)

// State is what became of an item.
type State string

// The states of an item.
const (
	StateWaiting  State = "waiting"  // for the reviewer
	StateApproved State = "approved" // the text as it is now
	StateOutdated State = "changed"  // approved, and edited since
	StateChanges  State = "changes"  // sent back
	StateAttached State = "attached" // nothing was asked
)

// Entry is one line of the log.
type Entry struct {
	Time  time.Time
	Row   string
	Event Event
	Doc   string // "" for a question without a document
	SHA   string // of the document, or of the question
	By    string
	Text  string
}

// Item is one document (or question) of one row, with its history.
type Item struct {
	Row     string
	Doc     string
	Ask     string // the last request's text
	AtBoard bool   // the last request is a check made by hand at the board
	State   State
	SHA     string // of what a decision would be on now
	Missing bool   // the document is no longer there
	History []Entry
}

// Waiting reports whether the reviewer has something to do.
func (i Item) Waiting() bool { return i.State == StateWaiting || i.State == StateOutdated }

// Decision is the reviewer's answer.
type Decision struct {
	By    string
	Row   string
	Doc   string
	Shown string
	Event Event // approve, changes or comment
	Text  string
}
