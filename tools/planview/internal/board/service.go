// SPDX-License-Identifier: MIT

package board

import "fmt"

type service struct {
	plan Plan
}

// New returns the board over a plan.
func New(plan Plan) Service {
	return &service{plan: plan}
}

func (s *service) View(doneLimit int) (View, error) {
	cards, err := s.plan.Cards()
	if err != nil {
		return View{}, err
	}
	view := View{Columns: make([]Column, len(columnOrder))}
	copy(view.Columns, columnOrder)
	for i := range view.Columns {
		col := &view.Columns[i]
		for _, c := range cards {
			if c.Column == col.Key {
				col.Cards = append(col.Cards, c)
			}
		}
		sortColumn(col.Key, col.Cards)
		if col.Key == Done && doneLimit > 0 && len(col.Cards) > doneLimit {
			col.Hidden = len(col.Cards) - doneLimit
			col.Cards = col.Cards[:doneLimit]
		}
	}
	return view, nil
}

func (s *service) Card(id string) (Card, error) {
	cards, err := s.plan.Cards()
	if err != nil {
		return Card{}, err
	}
	for _, c := range cards {
		if c.ID == id {
			return c, nil
		}
	}
	return Card{}, ErrNoCard
}

// Move writes the column's status. A card put on the column it lies on is
// left as it is (a blocked card dropped on In progress stays blocked). A card
// put on Done with no evidence yet gets the move itself as its evidence: the
// mover said so.
func (s *service) Move(m Move) error {
	status, ok := StatusOf(m.Column)
	if !ok {
		return ErrNoColumn
	}
	if m.By == "" {
		return ErrNobody
	}
	card, err := s.Card(m.ID)
	if err != nil {
		return err
	}
	if card.Column == m.Column {
		return nil
	}
	change := Change{ID: m.ID, Status: status, Note: fmt.Sprintf("moved from %s to %s on the board by %s", orNone(TitleOf(card.Column)), TitleOf(m.Column), m.By)}
	if m.Column == Done && card.Evidence == "" {
		change.Evidence = "moved to Done on the board by " + m.By
	}
	return s.plan.Change(change)
}

func orNone(title string) string {
	if title == "" {
		return "no column"
	}
	return title
}

func (s *service) Edit(e Edit) error {
	if e.By == "" {
		return ErrNobody
	}
	if _, err := s.Card(e.ID); err != nil {
		return err
	}
	change := Change{ID: e.ID, Owner: e.Owner, Size: e.Size}
	var err error
	if change.Title, err = clean(e.Title); err != nil {
		return err
	}
	if change.DoneWhen, err = clean(e.DoneWhen); err != nil {
		return err
	}
	if change.Note, err = noteOf(e); err != nil || change.Note == "" {
		return err // nothing to change is no error, and nothing is written
	}
	return s.plan.Change(change)
}

// noteOf is the note an edit leaves: what was changed and by whom, then the words added.
func noteOf(e Edit) (string, error) {
	said, err := clean(e.Note)
	if err != nil {
		return "", err
	}
	note := ""
	if words := changedWords(e); words != "" {
		note = fmt.Sprintf("%s changed on the board by %s", words, e.By)
	}
	if said != "" && note != "" {
		return note + ": " + said, nil
	}
	if said != "" {
		return fmt.Sprintf("%s (%s, on the board)", said, e.By), nil
	}
	return note, nil
}

func (s *service) Add(n NewCard) (string, error) {
	status, ok := StatusOf(n.Column)
	if !ok {
		return "", ErrNoColumn
	}
	if n.By == "" {
		return "", ErrNobody
	}
	title, err := clean(n.Title)
	if err != nil {
		return "", err
	}
	if title == "" {
		return "", ErrNeedsText
	}
	doneWhen, err := clean(n.DoneWhen)
	if err != nil {
		return "", err
	}
	return s.plan.Add(Addition{Parent: n.Parent, Title: title, DoneWhen: doneWhen, Deps: n.Deps, Owner: n.Owner, Size: n.Size,
		Status: status, Note: "added on the board by " + n.By})
}
