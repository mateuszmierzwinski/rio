// SPDX-License-Identifier: MIT

package review

import (
	"errors"
	"slices"
	"strings"
	"testing"
	"time"
)

// repo is every port in memory: the tests are about what a sequence of
// actions leaves behind, which a list of expected calls would not say.
type repo struct {
	entries []Entry
	docs    map[string]string
	notes   []string
	broken  error
}

func (r *repo) Append(e Entry) error {
	if r.broken != nil {
		return r.broken
	}
	r.entries = append(r.entries, e)
	return nil
}
func (r *repo) Has(row string) bool            { return row == "K2.1" || row == "GATE-A" }
func (r *repo) AddNote(row, note string) error { r.notes = append(r.notes, row+" "+note); return nil }

type logPort struct{ *repo }

func (l logPort) Read() ([]Entry, error) { return slices.Clone(l.entries), l.broken }

type docPort struct{ *repo }

func (d docPort) Read(path string) ([]byte, error) {
	text, found := d.docs[path]
	if !found {
		return nil, ErrNoDocument
	}
	return []byte(text), nil
}
func (d docPort) Add(row, name string, data []byte) (string, error) {
	path := "docs/plan/attachments/" + row + "/" + name
	d.docs[path] = string(data)
	return path, nil
}
func (d docPort) List() ([]string, error) { return nil, nil }

func newRepo() (*repo, Service) {
	r := &repo{docs: map[string]string{"docs/a.md": "first text"}}
	at := time.Date(2026, 12, 19, 12, 0, 0, 0, time.UTC)
	return r, NewService(logPort{r}, docPort{r}, r, func() time.Time { at = at.Add(time.Minute); return at })
}

func only(t *testing.T, s Service) Item {
	t.Helper()
	items, err := s.Items()
	if err != nil || len(items) != 1 {
		t.Fatalf("items = %+v, %v", items, err)
	}
	return items[0]
}

func must(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}

func approve(i Item) Decision {
	return Decision{By: "matt", Row: i.Row, Doc: i.Doc, Shown: i.SHA, Event: EventApprove}
}

func TestAnApprovalIsOfTheTextThatWasShown(t *testing.T) {
	r, s := newRepo()
	must(t, s.Request("claude", "K2.1", "docs/a.md", "four decisions"))
	i := only(t, s)
	if i.State != StateWaiting || !i.Waiting() || i.Ask != "four decisions" || i.SHA != SHA([]byte("first text")) {
		t.Fatalf("item = %+v", i)
	}
	must(t, s.Decide(approve(i)))
	if i = only(t, s); i.State != StateApproved || i.Waiting() {
		t.Fatalf("after the approval: %s", i.State)
	}
	if len(r.notes) != 1 || !strings.Contains(r.notes[0], "K2.1 (matt, panel) APPROVED docs/a.md @"+Short(i.SHA)) {
		t.Errorf("notes = %q", r.notes)
	}
	r.docs["docs/a.md"] = "second text"
	if i = only(t, s); i.State != StateOutdated || !i.Waiting() {
		t.Errorf("after an edit: %s", i.State)
	}
	r.docs["docs/a.md"] = "first text"
	if i = only(t, s); i.State != StateApproved {
		t.Errorf("after the edit was undone: %s", i.State)
	}
}

func TestATextThatChangedWhileItWasReadIsNotApproved(t *testing.T) {
	r, s := newRepo()
	must(t, s.Request("claude", "K2.1", "docs/a.md", ""))
	d := approve(only(t, s))
	r.docs["docs/a.md"] = "slipped in"
	if err := s.Decide(d); !errors.Is(err, ErrChanged) {
		t.Fatalf("err = %v", err)
	}
	if len(r.entries) != 1 || len(r.notes) != 0 {
		t.Errorf("something was recorded: %+v %q", r.entries, r.notes)
	}
}

func TestChangesAndThenANewRequest(t *testing.T) {
	_, s := newRepo()
	must(t, s.Request("claude", "K2.1", "docs/a.md", ""))
	d := approve(only(t, s))
	d.Event = EventChanges
	if err := s.Decide(d); !errors.Is(err, ErrNeedsText) {
		t.Errorf("changes without a word: %v", err)
	}
	d.Text = "16 MiB, not 32"
	must(t, s.Decide(d))
	if i := only(t, s); i.State != StateChanges || i.Waiting() {
		t.Errorf("state = %s", i.State)
	}
	must(t, s.Request("claude", "K2.1", "docs/a.md", "now 16"))
	if i := only(t, s); i.State != StateWaiting || len(i.History) != 3 {
		t.Errorf("state = %s, %d entries", i.State, len(i.History))
	}
}

func TestACommentDecidesNothing(t *testing.T) {
	_, s := newRepo()
	must(t, s.Request("claude", "K2.1", "docs/a.md", ""))
	d := approve(only(t, s))
	d.Event, d.Text = EventComment, "still reading"
	must(t, s.Decide(d))
	if i := only(t, s); i.State != StateWaiting {
		t.Errorf("state = %s", i.State)
	}
}

func TestAQuestionWithoutADocument(t *testing.T) {
	r, s := newRepo()
	must(t, s.Request("claude", "GATE-A", "", "May I close it?"))
	i := only(t, s)
	must(t, s.Decide(approve(i)))
	if only(t, s).State != StateApproved || !strings.Contains(r.notes[0], `APPROVED the question "May I close it?"`) {
		t.Errorf("notes = %q", r.notes)
	}
	must(t, s.Request("claude", "GATE-A", "", "And delete it?"))
	if err := s.Decide(approve(i)); !errors.Is(err, ErrChanged) {
		t.Errorf("an answer to the old question was taken for the new: %v", err)
	}
}

func TestAttachAndUpload(t *testing.T) {
	_, s := newRepo()
	must(t, s.Attach("matt", "K2.1", "docs/a.md", "see this"))
	must(t, s.Upload("matt", "K2.1", "notes.txt", []byte("mine"), ""))
	items, err := s.Items()
	if err != nil || len(items) != 2 || items[0].Doc != "docs/plan/attachments/K2.1/notes.txt" || items[0].State != StateAttached {
		t.Fatalf("items = %+v, %v", items, err)
	}
	if items[1].Waiting() {
		t.Error("an attachment waits for a decision")
	}
}

func TestRefusals(t *testing.T) {
	r, s := newRepo()
	must(t, s.Request("claude", "K2.1", "docs/a.md", ""))
	good := approve(only(t, s))
	with := func(change func(*Decision)) error { d := good; change(&d); return s.Decide(d) }
	for name, c := range map[string]struct{ got, want error }{
		"request of nothing":       {s.Request("claude", "K2.1", "", "  "), ErrNothing},
		"request on no row":        {s.Request("claude", "Z9", "docs/a.md", ""), ErrNoRow},
		"request of no document":   {s.Request("claude", "K2.1", "docs/none.md", ""), ErrNoDocument},
		"attach nothing":           {s.Attach("matt", "K2.1", "", ""), ErrNoDocument},
		"upload to no row":         {s.Upload("matt", "Z9", "a.txt", []byte("x"), ""), ErrNoRow},
		"a word too many":          {s.Request("claude", "K2.1", "", strings.Repeat("ż", maxText+1)), ErrTooLong},
		"decide on what was never": {with(func(d *Decision) { d.Doc = "docs/b.md" }), ErrNoItem},
		"another event":            {with(func(d *Decision) { d.Event = EventRequest }), ErrBadDecision},
		"a long comment":           {with(func(d *Decision) { d.Text = strings.Repeat("x", maxText+1) }), ErrTooLong},
	} {
		if !errors.Is(c.got, c.want) || !IsRefusal(c.got) {
			t.Errorf("%s: %v, want %v", name, c.got, c.want)
		}
	}
	delete(r.docs, "docs/a.md")
	if err := s.Decide(good); !errors.Is(err, ErrNoDocument) || !only(t, s).Missing {
		t.Errorf("a document that is gone: %v", err)
	}
	if len(r.entries) != 1 {
		t.Errorf("a refusal was recorded: %+v", r.entries)
	}
}

func TestABrokenLogIsNotAnEmptyOne(t *testing.T) {
	r, s := newRepo()
	r.broken = errors.New("disk")
	if _, err := s.Items(); !errors.Is(err, r.broken) || IsRefusal(err) {
		t.Errorf("err = %v", err)
	}
	if err := s.Request("claude", "K2.1", "", "?"); !errors.Is(err, r.broken) {
		t.Errorf("err = %v", err)
	}
}

func TestACheckAtTheBoardWaitsAndIsDecidedLikeAnyOther(t *testing.T) {
	_, s := newRepo()
	must(t, s.AtBoard("claude", "K2.1", "", "listen at the jack"))
	i := only(t, s)
	if !i.AtBoard || !i.Waiting() || i.Ask != "listen at the jack" {
		t.Fatalf("item = %+v", i)
	}
	must(t, s.Decide(approve(i)))
	if i = only(t, s); i.State != StateApproved || i.Waiting() {
		t.Fatalf("after the approval: %s", i.State)
	}
	must(t, s.Request("claude", "K2.1", "", "listen at the jack"))
	if i = only(t, s); i.AtBoard || !i.Waiting() {
		t.Errorf("asked again at the desk: %+v", i)
	}
}

func TestACheckAtTheBoardWithNothingToCheckIsRefused(t *testing.T) {
	_, s := newRepo()
	if err := s.AtBoard("claude", "K2.1", "", " "); !errors.Is(err, ErrNothing) {
		t.Errorf("err = %v", err)
	}
	if err := s.AtBoard("claude", "X9", "", "listen"); !errors.Is(err, ErrNoRow) {
		t.Errorf("an unknown row: %v", err)
	}
}
