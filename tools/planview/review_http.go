// SPDX-License-Identifier: MIT

package main

import (
	"crypto/rand"
	"crypto/subtle"
	"encoding/hex"
	"fmt"
	"html/template"
	"io"
	"log"
	"net"
	"net/http"
	"net/url"
	"path"
	"slices"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/planview/internal/markdown"
	"mattmierzwinski.com/rio/tools/planview/internal/review"
)

const (
	headerType  = "Content-Type"
	headerCache = "Cache-Control"
	noCache     = "no-cache"

	maxUpload   = 10 << 20
	maxForm     = maxUpload + 1<<20 // the file, and the fields beside it
	maxRendered = 1 << 20           // a longer document is offered as a file
)

// reviewPage is what web/review.html shows.
type reviewPage struct {
	Title     string
	Row       *Row
	Items     []itemView
	Open      *itemView // the one that is read and decided on
	Body      template.HTML
	File      string // a link to the document itself
	Image     bool
	Documents []string
	Reviewer  string
	CSRF      string
	Writable  bool
	Message   string
	Draft     string // a comment whose decision was refused
	// Unattached: the document asked for is not on the row yet (a screenshot
	// from the dashboard). It is shown, and a comment attaches it with the
	// comment; deciding on it waits until then.
	Unattached bool
}

// itemView is an item and the link that opens it.
type itemView struct {
	review.Item
	Href string
}

// reviewHandler serves the pages and actions of the review.
type reviewHandler struct {
	title    string
	reviewer string
	writable bool
	csrf     string
	store    *store
	service  review.Service
	docs     review.Documents
	page     *template.Template
}

// newReviewHandler returns the handler; its form token lives as long as the
// process, so a page from before a restart is told to reload.
func newReviewHandler(cfg config, st *store, page *template.Template) (*reviewHandler, error) {
	token := make([]byte, 32)
	if _, err := rand.Read(token); err != nil {
		return nil, err
	}
	docs, service := newReview(cfg)
	return &reviewHandler{title: cfg.title, reviewer: cfg.reviewer, writable: writable(cfg),
		csrf: hex.EncodeToString(token), store: st, service: service, docs: docs, page: page}, nil
}

// writable: decisions are taken only where not just anybody can reach the
// page. Beyond this machine that needs a token.
func writable(cfg config) bool {
	host, _, _ := net.SplitHostPort(cfg.listen)
	return cfg.reviewer != "" && (isLoopback(host) || cfg.token != "")
}

// routes adds the review's addresses to mux.
func (h *reviewHandler) routes(mux *http.ServeMux) {
	mux.HandleFunc("GET /review", h.show)
	mux.HandleFunc("GET /doc", h.file)
	mux.HandleFunc("POST /review-decide", h.act(h.decide))
	mux.HandleFunc("POST /review-attach", h.act(h.attach))
	mux.HandleFunc("POST /review-upload", h.act(h.upload))
}

// reviewHref is the page of one document (or question) of a row.
func reviewHref(row, doc string) string {
	q := url.Values{"row": {row}}
	if doc != "" {
		q.Set("doc", doc)
	}
	return "review?" + q.Encode()
}

// waiting lists what the dashboard puts first: what waits for a decision,
// and apart from it what waits for a check by hand at the board.
func (h *reviewHandler) waiting() (decide, atBoard []itemView, err error) {
	items, err := h.service.Items()
	if err != nil {
		return nil, nil, err
	}
	for _, i := range items {
		v := itemView{i, reviewHref(i.Row, i.Doc)}
		switch {
		case !i.Waiting():
		case i.AtBoard:
			atBoard = append(atBoard, v)
		default:
			decide = append(decide, v)
		}
	}
	return decide, atBoard, nil
}

// ── pages ─────────────────────────────────────────────────────────────────

func (h *reviewHandler) show(w http.ResponseWriter, r *http.Request) {
	h.render(w, r.URL.Query().Get("row"), r.URL.Query().Get("doc"), refusal{}, http.StatusOK)
}

// refusal is why an action was not done, and the comment it came with, which
// must not be lost.
type refusal struct{ message, draft string }

// render writes the page of a row, with the refusal when there was one.
func (h *reviewHandler) render(w http.ResponseWriter, rowID, doc string, no refusal, status int) {
	plan, _, err := h.store.get()
	if err != nil || plan.ByID[rowID] == nil {
		http.Error(w, "the plan has no such row", http.StatusNotFound)
		return
	}
	items, err := h.service.Items()
	if err != nil {
		log.Printf("review log: %v", err)
		http.Error(w, "the review log cannot be read: "+err.Error(), http.StatusInternalServerError)
		return
	}
	p := reviewPage{Title: h.title, Row: plan.ByID[rowID], Reviewer: h.reviewer, CSRF: h.csrf,
		Writable: h.writable, Message: no.message, Draft: no.draft}
	for _, i := range items {
		if i.Row == rowID {
			p.Items = append(p.Items, itemView{i, reviewHref(i.Row, i.Doc)})
		}
	}
	p.Open, p.Unattached = openOrUnattached(p.Items, rowID, doc)
	h.fillDocument(&p)
	if p.Documents, err = h.docs.List(); err != nil {
		log.Printf("documents: %v", err)
	}
	var buf strings.Builder
	if err := h.page.Execute(&buf, p); err != nil {
		log.Printf("render review: %v", err)
		http.Error(w, "render failed", http.StatusInternalServerError)
		return
	}
	w.Header().Set(headerType, "text/html; charset=utf-8")
	w.Header().Set(headerCache, "no-store")
	w.WriteHeader(status)
	_, _ = io.WriteString(w, buf.String())
}

// openItem is the item asked for, or the first that waits, or the newest.
// openOrUnattached is the item the page opens; when a document was asked for
// that the row does not have, that document, not yet attached, rather than
// another of the row's.
func openOrUnattached(items []itemView, row, doc string) (*itemView, bool) {
	open := openItem(items, doc)
	if doc == "" || (open != nil && open.Doc == doc) {
		return open, false
	}
	return &itemView{Item: review.Item{Row: row, Doc: doc}, Href: reviewHref(row, doc)}, true
}

func openItem(items []itemView, doc string) *itemView {
	i := slices.IndexFunc(items, func(i itemView) bool { return doc != "" && i.Doc == doc })
	if i < 0 {
		i = slices.IndexFunc(items, func(i itemView) bool { return i.Waiting() })
	}
	if i < 0 && len(items) > 0 {
		i = 0
	}
	if i < 0 {
		return nil
	}
	return &items[i]
}

// fillDocument renders what is open. **The digest the form carries is of the
// very bytes rendered here**: read a second time, they could be others.
func (h *reviewHandler) fillDocument(p *reviewPage) {
	if p.Open == nil || p.Open.Doc == "" {
		return
	}
	doc := p.Open.Doc
	data, err := h.docs.Read(doc)
	if err != nil {
		p.Open.Missing = true
		return
	}
	p.Open.SHA = review.SHA(data)
	p.File = "doc?" + url.Values{"path": {doc}}.Encode()
	switch ext := strings.ToLower(path.Ext(doc)); {
	case ext == ".png" || ext == ".jpg" || ext == ".jpeg":
		p.Image = true
	case ext == ".pdf" || len(data) > maxRendered:
	case ext == ".md":
		p.Body = markdown.Render(string(data), h.linker(p.Row.ID, doc))
	default:
		p.Body = template.HTML("<pre><code>" + template.HTMLEscapeString(string(data)) + "</code></pre>") //nolint:gosec // escaped
	}
}

// linker lets a document link to the web, to its own headings, and to other
// documents that may be shown.
func (h *reviewHandler) linker(_, doc string) markdown.Linker {
	return func(target string) string {
		u, err := url.Parse(target)
		if err != nil {
			return ""
		}
		switch {
		case u.Scheme == "http" || u.Scheme == "https":
			return u.String()
		case u.Scheme != "" || u.Host != "" || u.Path == "":
			return ""
		}
		to := path.Join(path.Dir(doc), u.Path)
		if _, err := h.docs.Read(to); err != nil {
			return ""
		}
		return "doc?" + url.Values{"path": {to}}.Encode()
	}
}

// contentTypes are the only types a document is served as: nothing that a
// browser would run.
var contentTypes = map[string]string{".pdf": "application/pdf", ".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg"}

func (h *reviewHandler) file(w http.ResponseWriter, r *http.Request) {
	name := r.URL.Query().Get("path")
	data, err := h.docs.Read(name)
	if err != nil {
		http.Error(w, review.ErrNoDocument.Error(), http.StatusNotFound)
		return
	}
	kind := contentTypes[strings.ToLower(path.Ext(name))]
	if kind == "" {
		kind = "text/plain; charset=utf-8"
	}
	w.Header().Set(headerType, kind)
	w.Header().Set(headerCache, "no-store")
	w.Header().Set("Content-Length", fmt.Sprint(len(data)))
	_, _ = w.Write(data)
}

// ── actions ───────────────────────────────────────────────────────────────

// act guards a form's action and answers it: back to the page when it was
// done, the page with the reason when it was refused.
func (h *reviewHandler) act(do func(*http.Request) (doc string, err error)) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !h.writable {
			http.Error(w, "this panel is read-only: it can be reached from other machines and has no token", http.StatusForbidden)
			return
		}
		r.Body = http.MaxBytesReader(w, r.Body, maxForm)
		if err := parseForm(r); err != nil {
			http.Error(w, "the form could not be read (a file may have 10 MB)", http.StatusBadRequest)
			return
		}
		if !h.fromThisPage(r) {
			http.Error(w, "not sent from this page: reload it and try again", http.StatusForbidden)
			return
		}
		row := r.PostFormValue("row")
		doc, err := do(r)
		switch {
		case err == nil:
			w.Header().Set("Location", reviewHref(row, doc))
			w.WriteHeader(http.StatusSeeOther)
		case review.IsRefusal(err):
			h.render(w, row, r.PostFormValue("doc"), refusal{err.Error(), r.PostFormValue("text")}, http.StatusConflict)
		default:
			log.Printf("review action: %v", err)
			http.Error(w, "nothing was recorded: "+err.Error(), http.StatusInternalServerError)
		}
	}
}

// parseForm reads either kind of form. ParseMultipartForm alone hides why a
// plain one could not be read.
func parseForm(r *http.Request) error {
	if strings.HasPrefix(r.Header.Get(headerType), "multipart/form-data") {
		return r.ParseMultipartForm(maxUpload)
	}
	return r.ParseForm()
}

// fromThisPage: the form carries this process's secret, which another site
// cannot read, and the browser does not say it came from elsewhere.
func (h *reviewHandler) fromThisPage(r *http.Request) bool {
	if site := r.Header.Get("Sec-Fetch-Site"); site != "" && site != "same-origin" {
		return false
	}
	if origin := r.Header.Get("Origin"); origin != "" {
		u, err := url.Parse(origin)
		if err != nil || u.Host != r.Host {
			return false
		}
	}
	return subtle.ConstantTimeCompare([]byte(r.PostFormValue("csrf")), []byte(h.csrf)) == 1
}

func (h *reviewHandler) decide(r *http.Request) (string, error) {
	doc := r.PostFormValue("doc")
	return doc, h.service.Decide(review.Decision{By: h.reviewer, Row: r.PostFormValue("row"), Doc: doc,
		Shown: r.PostFormValue("sha"), Event: review.Event(r.PostFormValue("decision")), Text: r.PostFormValue("text")})
}

func (h *reviewHandler) attach(r *http.Request) (string, error) {
	doc := strings.TrimSpace(r.PostFormValue("doc"))
	return doc, h.service.Attach(h.reviewer, r.PostFormValue("row"), doc, r.PostFormValue("text"))
}

func (h *reviewHandler) upload(r *http.Request) (string, error) {
	f, head, err := r.FormFile("file")
	if err != nil {
		return "", review.ErrBadName
	}
	defer func() { _ = f.Close() }()
	data, err := io.ReadAll(io.LimitReader(f, maxUpload+1))
	if err != nil {
		return "", err
	}
	return "", h.service.Upload(h.reviewer, r.PostFormValue("row"), cleanName(head.Filename), data, r.PostFormValue("text"))
}

// cleanName makes a file's name one this repository likes: no folders, and
// dashes for anything unusual.
func cleanName(name string) string {
	name = path.Base(strings.ReplaceAll(name, `\`, "/"))
	return strings.TrimLeft(strings.Map(func(r rune) rune {
		if r < 0x80 && (r == '.' || r == '_' || r == '-' || r >= '0' && r <= '9' || r >= 'A' && r <= 'Z' || r >= 'a' && r <= 'z') {
			return r
		}
		return '-'
	}, name), ".-_")
}

// onlyThisHost refuses a request that names another host. Without a token,
// the address is all that keeps a site whose name suddenly resolves to this
// machine (DNS rebinding) from reading the page as if it were its own.
func onlyThisHost(cfg config, next http.Handler) http.Handler {
	listenHost, port, _ := net.SplitHostPort(cfg.listen)
	if cfg.token != "" || !isLoopback(listenHost) {
		return next
	}
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		host, p, err := net.SplitHostPort(r.Host)
		if err != nil || p != port || !isLoopback(host) {
			http.Error(w, "open this panel as http://127.0.0.1:"+port+"/", http.StatusMisdirectedRequest)
			return
		}
		next.ServeHTTP(w, r)
	})
}

// when shows an entry's time as the page does.
func when(t time.Time) string { return t.Local().Format("2006-01-02 15:04") }
