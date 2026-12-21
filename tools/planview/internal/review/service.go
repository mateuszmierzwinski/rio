// SPDX-License-Identifier: MIT

package review

import (
	"errors"
	"slices"
	"strings"
)

type service struct {
	log   Log
	docs  Documents
	notes Notes
	now   Clock
}

// NewService returns the Service over its ports.
func NewService(log Log, docs Documents, notes Notes, now Clock) Service {
	return &service{log: log, docs: docs, notes: notes, now: now}
}

// subject is what an item is about.
type subject struct{ row, doc string }

func (s *service) Items() ([]Item, error) {
	entries, err := s.log.Read()
	if err != nil {
		return nil, err
	}
	items := map[subject]*Item{}
	var order []subject
	for _, e := range entries {
		key := subject{e.Row, e.Doc}
		if items[key] == nil {
			items[key] = &Item{Row: e.Row, Doc: e.Doc}
		}
		items[key].History = append(items[key].History, e)
		if opensItem(e.Event) {
			items[key].Ask = e.Text
			items[key].AtBoard = e.Event == EventAtBoard
		}
		order = append(slices.DeleteFunc(order, func(k subject) bool { return k == key }), key)
	}
	slices.Reverse(order)
	out := make([]Item, 0, len(order))
	for _, key := range order {
		s.judge(items[key])
		out = append(out, *items[key])
	}
	return out, nil
}

// judge fills in what a decision would be on now, and the item's state.
func (s *service) judge(i *Item) {
	i.SHA = SHA([]byte(i.Ask))
	if i.Doc != "" {
		data, err := s.docs.Read(i.Doc)
		i.Missing = err != nil
		i.SHA = ""
		if err == nil {
			i.SHA = SHA(data)
		}
	}
	i.State = stateOf(*i)
}

// stateOf looks at the last entry that moves an item: a request opens it, a
// decision closes it. A comment or an attachment does neither.
func stateOf(i Item) State {
	for _, e := range slices.Backward(i.History) {
		switch e.Event {
		case EventRequest, EventAtBoard:
			return StateWaiting
		case EventChanges:
			return StateChanges
		case EventApprove:
			if e.SHA != i.SHA {
				return StateOutdated
			}
			return StateApproved
		}
	}
	return StateAttached
}

func (s *service) Request(by, row, doc, text string) error {
	return s.ask(EventRequest, by, row, doc, text)
}

func (s *service) AtBoard(by, row, doc, text string) error {
	return s.ask(EventAtBoard, by, row, doc, text)
}

// ask opens an item: a document, a question, or both.
func (s *service) ask(event Event, by, row, doc, text string) error {
	if doc == "" && strings.TrimSpace(text) == "" {
		return ErrNothing
	}
	return s.put(event, by, row, doc, text)
}

func (s *service) Attach(by, row, doc, text string) error {
	if doc == "" {
		return ErrNoDocument
	}
	return s.put(EventAttach, by, row, doc, text)
}

func (s *service) Upload(by, row, name string, data []byte, text string) error {
	if !s.notes.Has(row) {
		return ErrNoRow
	}
	path, err := s.docs.Add(row, name, data)
	if err != nil {
		return err
	}
	return s.Attach(by, row, path, text)
}

// put records a request or an attachment of what is there now.
func (s *service) put(event Event, by, row, doc, text string) error {
	if !s.notes.Has(row) {
		return ErrNoRow
	}
	text, err := CleanText(text)
	if err != nil {
		return err
	}
	sha := SHA([]byte(text))
	if doc != "" {
		data, err := s.docs.Read(doc)
		if err != nil {
			return err
		}
		sha = SHA(data)
	}
	return s.log.Append(Entry{s.now(), row, event, doc, sha, by, text})
}

func (s *service) Decide(d Decision) error {
	text, err := CleanText(d.Text)
	if err != nil {
		return err
	}
	switch d.Event {
	case EventApprove:
	case EventChanges, EventComment:
		if text == "" {
			return ErrNeedsText
		}
	default:
		return ErrBadDecision
	}
	item, err := s.find(d.Row, d.Doc)
	if err != nil {
		return err
	}
	if item.Missing {
		return ErrNoDocument
	}
	if item.SHA != d.Shown {
		return ErrChanged
	}
	if err := s.log.Append(Entry{s.now(), d.Row, d.Event, d.Doc, item.SHA, d.By, text}); err != nil {
		return err
	}
	return s.notes.AddNote(d.Row, noteOf(d, item, text))
}

func (s *service) find(row, doc string) (Item, error) {
	items, err := s.Items()
	if err != nil {
		return Item{}, err
	}
	i := slices.IndexFunc(items, func(i Item) bool { return i.Row == row && i.Doc == doc })
	if i < 0 {
		return Item{}, ErrNoItem
	}
	return items[i], nil
}

// noteOf is the decision as the plan's notes have it.
func noteOf(d Decision, i Item, text string) string {
	verb := map[Event]string{EventApprove: "APPROVED", EventChanges: "CHANGES REQUESTED on", EventComment: "comment on"}[d.Event]
	what := "the question \"" + OneLine(i.Ask) + "\""
	if d.Doc != "" {
		what = d.Doc + " @" + Short(i.SHA)
	}
	note := "(" + d.By + ", panel) " + verb + " " + what
	if text != "" {
		note += ": " + OneLine(text)
	}
	return note
}

// IsRefusal reports whether err is something the reviewer can put right, as
// against a failure of the program.
func IsRefusal(err error) bool {
	for _, known := range []error{ErrNoDocument, ErrNoRow, ErrNoItem, ErrChanged, ErrNeedsText, ErrTooLong,
		ErrNothing, ErrBadDecision, ErrBadName} {
		if errors.Is(err, known) {
			return true
		}
	}
	return false
}
