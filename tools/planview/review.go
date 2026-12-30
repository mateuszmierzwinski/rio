// SPDX-License-Identifier: MIT

package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"time"

	"mattmierzwinski.com/rio/tools/planview/internal/adapters/files"
	"mattmierzwinski.com/rio/tools/planview/internal/review"
)

// errPlanInvalid: a note would leave a plan that does not validate.
var errPlanInvalid = errors.New("planview: the update would leave the plan invalid; nothing written")

// planNotes is review.Notes over the plan's CSV.
type planNotes struct {
	path   string
	owners []string
}

func (n *planNotes) Has(row string) bool {
	data, err := os.ReadFile(n.path)
	if err != nil {
		return false
	}
	r := Parse(data, n.owners).ByID[row]
	return r != nil && r.Workable()
}

func (n *planNotes) AddNote(row, note string) error {
	return changePlan(n.path, n.owners, Update{ID: row, Note: note, Today: time.Now().Format("2006-01-02")})
}

// changePlan applies u to the plan at path under the plan's lock, so that the
// panel and the command line never write over each other's change.
func changePlan(path string, owners []string, u Update) error {
	return rewritePlan(path, owners, func(data []byte) ([]byte, error) { return applyUpdate(data, u) })
}

// addToPlan adds a card to the plan at path the same way and returns its id.
func addToPlan(path string, owners []string, c NewCard) (string, error) {
	id := ""
	err := rewritePlan(path, owners, func(data []byte) ([]byte, error) {
		out, given, err := applyAdd(data, c)
		id = given
		return out, err
	})
	return id, err
}

// rewritePlan reads the plan under its lock, has change make the new text,
// and writes it back only when it still validates.
func rewritePlan(path string, owners []string, change func([]byte) ([]byte, error)) error {
	unlock, err := files.Lock(filepath.Dir(path))
	if err != nil {
		return err
	}
	defer unlock()
	data, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	if data, err = change(data); err != nil {
		return err
	}
	if p := Parse(data, owners); len(p.Errors) > 0 {
		return fmt.Errorf("%w: %s", errPlanInvalid, p.Errors[0])
	}
	return writeAtomically(path, data)
}

// repositoryOf is the root a plan at <root>/docs/plan/devplan.csv belongs to.
func repositoryOf(csvPath string) string { return filepath.Join(filepath.Dir(csvPath), "..", "..") }

// newReview wires the review over the repository the plan is in.
func newReview(cfg config) (review.Documents, review.Service) {
	root := repositoryOf(cfg.csvPath)
	docs := files.NewDocuments(root)
	return docs, review.NewService(files.NewLog(root), docs, &planNotes{cfg.csvPath, cfg.owners}, time.Now)
}

// runRequest puts a document or a question before the reviewer from the
// command line. There is no such way to decide: that is done on the page, by
// a person.
func runRequest(cfg config, by, row, doc, text string, atBoard bool) int {
	_, service := newReview(cfg)
	ask, where := service.Request, "waits for %s at %s\n"
	if atBoard {
		ask, where = service.AtBoard, "waits for %s, at the board, at %s\n"
	}
	if err := ask(by, row, doc, text); err != nil {
		fmt.Fprintln(os.Stderr, "planview:", err)
		return 1
	}
	fmt.Printf("%s: "+where, row, cfg.reviewer, reviewHref(row, doc))
	return 0
}

// runReviews prints what became of every item, for a script or an agent.
func runReviews(cfg config) int {
	_, service := newReview(cfg)
	items, err := service.Items()
	if err != nil {
		fmt.Fprintln(os.Stderr, "planview:", err)
		return 1
	}
	for _, i := range items {
		last := i.History[len(i.History)-1]
		fmt.Printf("%-8s %-9s %s @%s  %s %s by %s: %s\n", i.Row, i.State, orText(i.Doc, "(question)"), review.Short(i.SHA),
			last.Time.Local().Format("2006-01-02 15:04"), last.Event, last.By, review.OneLine(last.Text))
	}
	return 0
}

func orText(s, fallback string) string {
	if s == "" {
		return fallback
	}
	return s
}
