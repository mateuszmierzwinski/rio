// SPDX-License-Identifier: MIT

package main

import (
	"encoding/json"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func (p *panel) plan() string {
	data, _ := os.ReadFile(filepath.Join(p.root, "docs/plan/devplan.csv"))
	return string(data)
}

func (p *panel) form(fields map[string]string) url.Values {
	v := url.Values{"csrf": {p.csrf}}
	for k, f := range fields {
		v.Set(k, f)
	}
	return v
}

func TestTheBoardIsThePanelsFirstPage(t *testing.T) {
	p := newPanel(t, nil)
	w := p.get("/")
	page := w.Body.String()
	if w.Code != http.StatusOK {
		t.Fatalf("board: %d %s", w.Code, page)
	}
	review := page[strings.Index(page, `data-column="review"`):strings.Index(page, `data-column="done"`)]
	if !strings.Contains(review, `data-id="K2.1"`) || !strings.Contains(review, "waits for you") || !strings.Contains(review, "docs/areas.md") {
		t.Errorf("a card with a document that waits for the reviewer is not on Review:\n%s", review)
	}
	for _, want := range []string{`data-column="backlog"`, `data-column="progress"`, `data-column="review"`, `data-id="K2.1"`, "Design note", `draggable="true"`, "New card"} {
		if !strings.Contains(page, want) {
			t.Errorf("the board lacks %q", want)
		}
	}
	if w := p.get("/static/board.js"); w.Code != http.StatusOK || !strings.Contains(w.Header().Get("Content-Type"), "javascript") {
		t.Errorf("script: %d %s", w.Code, w.Header().Get("Content-Type"))
	}
	if w := p.get("/static/board.css"); w.Code != http.StatusOK || !strings.Contains(w.Header().Get("Content-Type"), "css") {
		t.Errorf("styles: %d", w.Code)
	}
	if w := p.get("/nothing-here"); w.Code != http.StatusNotFound {
		t.Errorf("another path is not the board: %d", w.Code)
	}
}

func TestACardsDetails(t *testing.T) {
	p := newPanel(t, nil)
	w := p.get("/api/card?id=K2.1")
	var card struct {
		ID, Title, Column string
		Notes             []string
	}
	if err := json.Unmarshal(w.Body.Bytes(), &card); err != nil || w.Code != http.StatusOK {
		t.Fatalf("card: %d %v", w.Code, err)
	}
	if card.ID != "K2.1" || card.Title != "Design note" || card.Column != "review" {
		t.Errorf("card = %+v", card)
	}
	if w := p.get("/api/card?id=Z9"); w.Code != http.StatusNotFound {
		t.Errorf("a card the plan has not: %d", w.Code)
	}
}

func TestDraggingACardChangesItsStatus(t *testing.T) {
	p := newPanel(t, nil)
	w := p.post("/board-move", p.form(map[string]string{"id": "K2.2", "column": "review"}), nil)
	if w.Code != http.StatusOK || !strings.Contains(w.Body.String(), `"id": "K2.2"`) {
		t.Fatalf("move: %d %s", w.Code, w.Body)
	}
	if plan := p.plan(); !strings.Contains(plan, "K2.2,sub,K2,Heard at the jack,Heard,,both,S,review,") ||
		!strings.Contains(plan, "moved from In progress to Review on the board by matt") {
		t.Errorf("the plan after the move:\n%s", plan)
	}
	if w := p.post("/board-move", p.form(map[string]string{"id": "K2.2", "column": "done"}), nil); w.Code != http.StatusOK ||
		!strings.Contains(p.plan(), "moved to Done on the board by matt") {
		t.Errorf("done: %d\n%s", w.Code, p.plan())
	}
	for name, f := range map[string]map[string]string{"no such column": {"id": "K2.2", "column": "dropped"}, "no such card": {"id": "Z9", "column": "todo"}} {
		if w := p.post("/board-move", p.form(f), nil); w.Code != http.StatusConflict || !strings.Contains(w.Body.String(), `"error"`) {
			t.Errorf("%s: %d %s", name, w.Code, w.Body)
		}
	}
}

func TestEditingAndAddingCards(t *testing.T) {
	p := newPanel(t, nil)
	w := p.post("/board-edit", p.form(map[string]string{"id": "K2.2", "title": "Heard at the jack, both sides", "note": "as we said"}), nil)
	if w.Code != http.StatusOK || !strings.Contains(p.plan(), `"Heard at the jack, both sides"`) ||
		!strings.Contains(p.plan(), "title changed on the board by matt: as we said") {
		t.Fatalf("edit: %d %s\n%s", w.Code, w.Body, p.plan())
	}
	w = p.post("/board-add", p.form(map[string]string{"parent": "K2", "title": "A new card", "done_when": "seen", "column": "backlog", "owner": "claude", "size": "M"}), nil)
	if w.Code != http.StatusOK || !strings.Contains(w.Body.String(), `"id": "K2.3"`) ||
		!strings.Contains(p.plan(), "K2.3,sub,K2,A new card,seen,,claude,M,later,") {
		t.Fatalf("add: %d %s\n%s", w.Code, w.Body, p.plan())
	}
	before := p.plan()
	for name, f := range map[string]map[string]string{
		"an owner the plan does not know": {"parent": "K2", "title": "t", "column": "todo", "owner": "mallory", "size": "M"},
		"no title":                        {"parent": "K2", "title": " ", "column": "todo", "owner": "claude", "size": "M"},
		"under a track":                   {"parent": "K", "title": "t", "column": "todo", "owner": "claude", "size": "M"},
	} {
		if w := p.post("/board-add", p.form(f), nil); w.Code != http.StatusConflict {
			t.Errorf("%s: %d %s", name, w.Code, w.Body)
		}
	}
	if p.plan() != before {
		t.Error("a refused card changed the plan")
	}
}

// Another site's page cannot move a card: it has not this process's secret,
// and the browser says where the form came from.
func TestCVEAnotherSiteCannotMoveACard(t *testing.T) {
	p := newPanel(t, nil)
	before := p.plan()
	if w := p.post("/board-move", url.Values{"id": {"K2.2"}, "column": {"done"}}, nil); w.Code != http.StatusForbidden {
		t.Errorf("no secret: %d", w.Code)
	}
	cross := func(r *http.Request) { r.Header.Set("Sec-Fetch-Site", "cross-site") }
	if w := p.post("/board-move", p.form(map[string]string{"id": "K2.2", "column": "done"}), cross); w.Code != http.StatusForbidden {
		t.Errorf("from another site: %d", w.Code)
	}
	elsewhere := func(r *http.Request) { r.Header.Set("Origin", "http://evil.example") }
	if w := p.post("/board-add", p.form(map[string]string{"parent": "K2", "title": "t", "column": "todo", "owner": "claude", "size": "M"}), elsewhere); w.Code != http.StatusForbidden {
		t.Errorf("another origin: %d", w.Code)
	}
	if p.plan() != before {
		t.Error("the plan changed")
	}
}

// Reachable from other machines and without a token, the board shows and takes nothing.
func TestCVETheBoardIsReadOnlyBeyondThisMachineWithoutAToken(t *testing.T) {
	p := newPanel(t, func(c *config) { c.listen = "0.0.0.0:8088" })
	before := p.plan()
	r := p.post("/board-move", p.form(map[string]string{"id": "K2.2", "column": "done"}), func(r *http.Request) { r.Host = "0.0.0.0:8088" })
	if r.Code != http.StatusForbidden || p.plan() != before {
		t.Errorf("a move on a read-only panel: %d", r.Code)
	}
}

// A card's text is whoever's it is: shown as text, never as markup.
func TestCVEACardsTextIsNotMarkup(t *testing.T) {
	p := newPanel(t, nil)
	w := p.post("/board-add", p.form(map[string]string{"parent": "K2", "title": `<script>alert(1)</script>`, "column": "todo", "owner": "claude", "size": "S"}), nil)
	if w.Code != http.StatusOK {
		t.Fatalf("add: %d %s", w.Code, w.Body)
	}
	if page := p.get("/").Body.String(); strings.Contains(page, "<script>alert(1)") || !strings.Contains(page, "&lt;script&gt;alert(1)") {
		t.Error("a card's title reached the page as markup")
	}
}
