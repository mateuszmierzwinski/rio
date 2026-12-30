// SPDX-License-Identifier: MIT

package main

import (
	"errors"
	"html/template"
	"log"
	"net/http"

	"mattmierzwinski.com/rio/tools/planview/internal/board"
)

const doneShown = 30 // cards the Done column lists before "show all"

// taskView is a task a new card can be put under.
type taskView struct {
	ID    string
	Title string
	Track string
}

// boardPage is what the board's template is given.
type boardPage struct {
	Title    string
	Columns  []board.Column
	Tracks   []*Track
	Tasks    []taskView
	Owners   []string
	Sizes    []string
	Counts   Counts
	Percent  int
	Waiting  int // documents and questions that wait for the reviewer
	Writable bool
	Reviewer string
	Csrf     string
	Version  string
	All      bool // the Done column lists every card
}

// boardHandler serves the board and takes its changes. What may write, and
// whether a form came from this page, is the review handler's to say: one
// secret and one rule for both.
type boardHandler struct {
	title   string
	owners  []string
	store   *store
	reviews *reviewHandler
	service board.Service
	page    *template.Template
	shots   func(*Plan) []shotView
}

func newBoardHandler(cfg config, st *store, reviews *reviewHandler, page *template.Template) *boardHandler {
	return &boardHandler{title: cfg.title, owners: cfg.owners, store: st, reviews: reviews, service: board.New(newBoardPlan(cfg, st, asksOf(reviews))),
		page: page, shots: func(p *Plan) []shotView { return screenshots(cfg, p) }}
}

// asksOf gives the board what waits for the reviewer, by row: the decisions
// and the checks at the board alike. A log that cannot be read asks nothing
// here; the tree page says so.
func asksOf(reviews *reviewHandler) func() map[string][]board.Ask {
	return func() map[string][]board.Ask {
		decide, atBoard, err := reviews.waiting()
		if err != nil {
			return nil
		}
		asked := map[string][]board.Ask{}
		for _, i := range append(decide, atBoard...) {
			text := i.Doc
			if text == "" {
				text = "a question"
			}
			asked[i.Row] = append(asked[i.Row], board.Ask{Text: text, Href: i.Href})
		}
		return asked
	}
}

// routes adds the board's addresses to mux. The board is the panel's first page.
func (h *boardHandler) routes(mux *http.ServeMux) {
	mux.HandleFunc("GET /{$}", h.show)
	for _, name := range []string{"board.css", "board.js"} {
		mux.HandleFunc("GET /static/"+name, staticFile("web/"+name))
	}
	mux.HandleFunc("GET /api/card", h.card)
	mux.HandleFunc("POST /board-move", h.act(h.move))
	mux.HandleFunc("POST /board-edit", h.act(h.edit))
	mux.HandleFunc("POST /board-add", h.act(h.add))
}

func (h *boardHandler) show(w http.ResponseWriter, r *http.Request) {
	p, _, err := h.store.get()
	if err != nil {
		http.Error(w, "plan unavailable: "+err.Error(), http.StatusServiceUnavailable)
		return
	}
	all := r.URL.Query().Get("done") == "all"
	view, err := h.service.View(map[bool]int{true: 0, false: doneShown}[all])
	if err != nil {
		http.Error(w, "plan unavailable: "+err.Error(), http.StatusServiceUnavailable)
		return
	}
	waiting, atBoard, _ := h.reviews.waiting()
	d := boardPage{Title: h.title, Columns: view.Columns, Tracks: p.Tracks, Tasks: tasksOf(p), Owners: h.owners, Sizes: Sizes,
		Counts: p.Counts, Percent: p.Counts.Percent(), Waiting: len(waiting) + len(atBoard), Writable: h.reviews.writable,
		Reviewer: h.reviews.reviewer, Csrf: h.reviews.csrf, Version: pageVersion(p, h.reviews, h.shots(p)), All: all}
	w.Header().Set(headerType, "text/html; charset=utf-8")
	w.Header().Set(headerCache, "no-store")
	if err := h.page.Execute(w, d); err != nil {
		log.Printf("render board: %v", err)
	}
}

// tasksOf lists the tasks of the plan, in its order.
func tasksOf(p *Plan) []taskView {
	var tasks []taskView
	for _, r := range p.Rows {
		if r.Kind == "task" {
			tasks = append(tasks, taskView{ID: r.ID, Title: r.Title, Track: r.Parent})
		}
	}
	return tasks
}

func (h *boardHandler) card(w http.ResponseWriter, r *http.Request) {
	card, err := h.service.Card(r.URL.Query().Get("id"))
	if err != nil {
		http.Error(w, err.Error(), http.StatusNotFound)
		return
	}
	writeJSON(w, card)
}

// answer is what a change is answered with.
type answer struct {
	ID    string `json:"id,omitempty"`
	Error string `json:"error,omitempty"`
}

// act wraps a change: only where the panel may write, only from this page,
// and answered as JSON for the page's script.
func (h *boardHandler) act(do func(*http.Request) (string, error)) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !h.reviews.writable {
			refuse(w, http.StatusForbidden, "this panel is read-only: it can be reached from other machines and has no token")
			return
		}
		r.Body = http.MaxBytesReader(w, r.Body, maxForm)
		if err := r.ParseForm(); err != nil {
			refuse(w, http.StatusBadRequest, "the form could not be read")
			return
		}
		if !h.reviews.fromThisPage(r) {
			refuse(w, http.StatusForbidden, "not sent from this page: reload it and try again")
			return
		}
		id, err := do(r)
		if err != nil {
			refuse(w, statusOf(err), err.Error())
			return
		}
		writeJSON(w, answer{ID: id})
	}
}

// statusOf tells a refusal the page can show from a failure of the server's.
func statusOf(err error) int {
	for _, known := range []error{board.ErrNoColumn, board.ErrNoCard, board.ErrNeedsText, board.ErrTooLong, board.ErrNobody,
		errUpdate, errPlanInvalid} {
		if errors.Is(err, known) {
			return http.StatusConflict
		}
	}
	log.Printf("board action: %v", err)
	return http.StatusInternalServerError
}

func refuse(w http.ResponseWriter, status int, message string) {
	w.Header().Set(headerType, "application/json")
	w.Header().Set(headerCache, "no-store")
	w.WriteHeader(status) // writeJSON's own headers are the same, and come too late to matter
	writeJSON(w, answer{Error: message})
}

func (h *boardHandler) move(r *http.Request) (string, error) {
	id := r.PostFormValue("id")
	return id, h.service.Move(board.Move{ID: id, Column: r.PostFormValue("column"), By: h.reviews.reviewer})
}

func (h *boardHandler) edit(r *http.Request) (string, error) {
	id := r.PostFormValue("id")
	return id, h.service.Edit(board.Edit{ID: id, Title: r.PostFormValue("title"), DoneWhen: r.PostFormValue("done_when"),
		Owner: r.PostFormValue("owner"), Size: r.PostFormValue("size"), Note: r.PostFormValue("note"), By: h.reviews.reviewer})
}

func (h *boardHandler) add(r *http.Request) (string, error) {
	return h.service.Add(board.NewCard{Parent: r.PostFormValue("parent"), Title: r.PostFormValue("title"),
		DoneWhen: r.PostFormValue("done_when"), Deps: r.PostFormValue("depends_on"), Owner: r.PostFormValue("owner"),
		Size: r.PostFormValue("size"), Column: r.PostFormValue("column"), By: h.reviews.reviewer})
}
