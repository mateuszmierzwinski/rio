// SPDX-License-Identifier: MIT

// Command planview serves a progress dashboard for a development plan kept as a CSV file in
// a git repository, with a page where the reviewer reads documents and decides on them, and
// validates that file from the command line.
//
//	planview -check docs/plan/devplan.csv          # validate, exit 1 on errors
//	planview -csv docs/plan/devplan.csv -listen 127.0.0.1:8088
package main

import (
	"context"
	"crypto/subtle"
	"embed"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"html/template"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"mattmierzwinski.com/rio/tools/planview/internal/board"
	"mattmierzwinski.com/rio/tools/planview/internal/review"
)

//go:embed web/page.html web/app.js web/review.html web/review.css web/board.html web/board.css web/board.js
var webFS embed.FS

const cookieName = "planview_token"

type config struct {
	csvPath string
	listen  string
	token   string
	title   string
	git     bool
	owners  []string
	ready   int
	// reviewer is whose decisions the page records; "" makes it read-only.
	reviewer string
	// shotsDir holds the desktop's screenshots, under refs/; shotsRow is the row a
	// picture no row names is commented on; shotsCount how many are shown.
	shotsDir   string
	shotsRow   string
	shotsCount int
	// allowed: the networks the panel is served to; none means everyone.
	allowed []*net.IPNet
}

func main() {
	var (
		cfg    config
		owners string
		check  bool
		strict bool
	)
	flag.StringVar(&cfg.csvPath, "csv", "docs/plan/devplan.csv", "path to the plan CSV")
	flag.StringVar(&cfg.listen, "listen", "127.0.0.1:8088", "address to serve on")
	flag.StringVar(&cfg.token, "token", os.Getenv("PLANVIEW_TOKEN"), "access token (default $PLANVIEW_TOKEN); empty disables auth")
	flag.StringVar(&cfg.title, "title", "Development plan", "page title")
	flag.BoolVar(&cfg.git, "git", true, "show recent git commits that touched the CSV")
	flag.StringVar(&owners, "owners", "claude,matt,both", "comma-separated allowed owner values")
	flag.IntVar(&cfg.ready, "ready-limit", 25, "max items in the dashboard's Ready list")
	flag.BoolVar(&check, "check", false, "validate the CSV (path as argument or -csv) and exit")
	flag.BoolVar(&strict, "strict", false, "with -check, also fail on warnings")
	flag.StringVar(&cfg.reviewer, "reviewer", "matt", "whose decisions the review page records; empty makes the page read-only")
	flag.StringVar(&cfg.shotsDir, "shots", "refs/ui", "directory of the desktop's screenshots, under refs/; empty shows none")
	flag.StringVar(&cfg.shotsRow, "shots-row", "E4.3", "row a screenshot no row's evidence names is commented on")
	flag.IntVar(&cfg.shotsCount, "shots-count", 8, "how many of the newest screenshots the dashboard shows")
	reviews := flag.Bool("reviews", false, "print what waits for the reviewer and what was decided, and exit")
	request := flag.String("request", "", "put a document (-doc) or a question (-note) of this row before the reviewer, and exit")
	doc := flag.String("doc", "", "with -request: the document, relative to the repository")
	by := flag.String("by", "claude", "with -request: who asks")
	atBoard := flag.Bool("at-board", false, "with -request: a check made by hand at the board, listed apart until the reviewer is back at it")
	var upd Update
	flag.StringVar(&upd.ID, "update", "", "edit row ID (with -status/-started/-finished/-evidence/-note) and exit")
	flag.StringVar(&upd.Status, "status", "", "with -update: the new status")
	flag.StringVar(&upd.Started, "started", "", "with -update: the start date (default today when -status doing)")
	flag.StringVar(&upd.Finished, "finished", "", "with -update: the finish date (default today when -status done)")
	flag.StringVar(&upd.Evidence, "evidence", "", "with -update: the evidence (commit, path or log anchor)")
	flag.StringVar(&upd.Note, "note", "", "with -update: a note, appended dated after the existing ones; with -request: what is asked")
	flag.StringVar(&upd.Today, "today", time.Now().Format("2006-01-02"), "with -update: today's date")
	flag.StringVar(&upd.Title, "title-to", "", "with -update: the row's new title")
	flag.StringVar(&upd.DoneWhen, "done-when", "", "with -update: the row's new done_when; with -add: the card's")
	flag.StringVar(&upd.Owner, "owner", "", "with -update: the row's new owner; with -add: the card's")
	flag.StringVar(&upd.Size, "size", "", "with -update: the row's new size; with -add: the card's (S, M or L)")
	var card board.NewCard
	flag.StringVar(&card.Parent, "add", "", "add a card under this task (with -card-title, -done-when, -owner, -size, -depends, -column) and exit")
	flag.StringVar(&card.Title, "card-title", "", "with -add: the card's title")
	flag.StringVar(&card.Deps, "depends", "", "with -add: the ids it depends on, separated by spaces")
	flag.StringVar(&card.Column, "column", board.Todo, "with -add or -move: the board's column (backlog, todo, progress, review, done)")
	move := flag.String("move", "", "put this card on -column, as dragging it on the board does, and exit")
	allow := flag.String("allow", "", "serve only these networks (CIDR, comma-separated) and this machine; empty serves everyone")
	flag.Parse()
	cfg.owners = strings.Split(owners, ",")
	var err error
	if cfg.allowed, err = parseAllowed(*allow); err != nil {
		fmt.Fprintln(os.Stderr, "planview:", err)
		flag.Usage()
		os.Exit(1)
	}

	if *request != "" {
		os.Exit(runRequest(cfg, *by, *request, *doc, upd.Note, *atBoard))
	}
	if *reviews {
		os.Exit(runReviews(cfg))
	}
	if card.Parent != "" {
		card.DoneWhen, card.Owner, card.Size = upd.DoneWhen, upd.Owner, upd.Size
		os.Exit(runAdd(cfg, *by, card))
	}
	if *move != "" {
		os.Exit(runMove(cfg, *by, *move, card.Column))
	}
	if upd.ID != "" {
		os.Exit(runUpdate(cfg.csvPath, upd, cfg.owners))
	}
	if check {
		path := cfg.csvPath
		if flag.NArg() > 0 {
			path = flag.Arg(0)
		}
		os.Exit(runCheck(path, cfg.owners, strict))
	}
	if err := serve(cfg); err != nil {
		log.Fatal(err)
	}
}

func runCheck(path string, owners []string, strict bool) int {
	data, err := os.ReadFile(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		return 1
	}
	p := Parse(data, owners)
	for _, e := range p.Errors {
		fmt.Printf("%s:%s ERROR\n", path, e)
	}
	for _, w := range p.Warnings {
		fmt.Printf("%s:%s WARN\n", path, w)
	}
	c := p.Counts
	fmt.Printf("%s: %d rows, %d tracks; %d/%d done (%d%%), %d doing, %d blocked, %d ready; %d errors, %d warnings\n",
		path, len(p.Rows), len(p.Tracks), c.Done, c.Active(), c.Percent(), c.Doing, c.Blocked, c.Ready,
		len(p.Errors), len(p.Warnings))
	if len(p.Errors) > 0 || (strict && len(p.Warnings) > 0) {
		return 1
	}
	return 0
}

// store re-reads the CSV on demand and caches the parse by content hash.
type store struct {
	cfg  config
	mu   sync.Mutex
	plan *Plan
	mod  time.Time
}

func (s *store) get() (*Plan, time.Time, error) {
	data, err := os.ReadFile(s.cfg.csvPath)
	if err != nil {
		return nil, time.Time{}, err
	}
	fi, err := os.Stat(s.cfg.csvPath)
	if err != nil {
		return nil, time.Time{}, err
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	p := Parse(data, s.cfg.owners)
	if s.plan != nil && s.plan.Version == p.Version {
		return s.plan, s.mod, nil
	}
	s.plan, s.mod = p, fi.ModTime()
	return p, s.mod, nil
}

type commit struct {
	Hash, Date, Author, Subject string
}

func gitLog(ctx context.Context, csvPath string, n int) []commit {
	dir, file := filepath.Split(csvPath)
	if dir == "" {
		dir = "."
	}
	ctx, cancel := context.WithTimeout(ctx, 3*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, "git", "-C", dir, "log", fmt.Sprintf("-n%d", n),
		"--date=format:%Y-%m-%d %H:%M", "--pretty=format:%h%x1f%ad%x1f%an%x1f%s", "--", file)
	out, err := cmd.Output()
	if err != nil {
		return nil
	}
	var cs []commit
	for _, line := range strings.Split(strings.TrimSpace(string(out)), "\n") {
		f := strings.Split(line, "\x1f")
		if len(f) == 4 {
			cs = append(cs, commit{f[0], f[1], f[2], f[3]})
		}
	}
	return cs
}

type gateView struct {
	Row       *Row
	DepsDone  int
	DepsTotal int
}

type pageData struct {
	Title     string
	Plan      *Plan
	Modified  string
	Path      string
	Doing     []*Row
	Blocked   []*Row
	Ready     []*Row
	ReadyMore int
	Waiting   []itemView
	AtBoard   []itemView // waiting too, but for a check by hand at the board
	Reviewer  string
	Gates     []gateView
	Commits   []commit
	Version   string // of everything on the page
	// ReviewError: the log cannot be read, which must not look like "nothing waits".
	ReviewError string
	Owners      []string
	Statuses    []string
	Shots       []shotView // the desktop's newest screenshots, newest first
}

var funcs = template.FuncMap{
	"bar":       barSVG,
	"add":       func(a, b int) int { return a + b },
	"lower":     strings.ToLower,
	"join":      strings.Join,
	"glyph":     glyph,
	"search":    searchText,
	"notes":     splitNotes,
	"short":     review.Short,
	"when":      when,
	"stateText": stateText,
	"eventText": eventText,
	"pct":       func(c Counts) int { return c.Percent() },
	"active":    func(c Counts) int { return c.Active() },
	"in":        contains,
	// openTask: tasks with work in progress, blocked or ready start expanded.
	"openTask": func(t *Task) bool { return t.Counts.Doing+t.Counts.Blocked+t.Counts.Ready > 0 },
	"taskComplete": func(t *Task) bool {
		return t.Counts.Active() > 0 && t.Counts.Done == t.Counts.Active()
	},
}

// barSVG renders a stacked progress bar on the server (no JS charting).
func barSVG(c Counts, height int) template.HTML {
	const w = 1000
	total := c.Active()
	var b strings.Builder
	fmt.Fprintf(&b, `<svg class="bar" viewBox="0 0 %d %d" preserveAspectRatio="none" role="img" aria-label="%d of %d done" style="height:%dpx">`,
		w, height, c.Done, total, height)
	fmt.Fprintf(&b, `<rect x="0" y="0" width="%d" height="%d" fill="#ebe7f2"/>`, w, height)
	x := 0.0
	seg := func(n int, fill string) {
		if n == 0 || total == 0 {
			return
		}
		ww := float64(w) * float64(n) / float64(total)
		fmt.Fprintf(&b, `<rect x="%.2f" y="0" width="%.2f" height="%d" fill="%s"/>`, x, ww, height, fill)
		x += ww
	}
	seg(c.Done, "#422186")
	seg(c.Doing, "#9d86d6")
	seg(c.Blocked, "#b3261e")
	b.WriteString(`</svg>`)
	return template.HTML(b.String())
}

// glyph renders a status marker as inline SVG so it looks the same in every font.
// Only constant markup is emitted; status and kind just select a branch.
func glyph(status, kind string) template.HTML {
	const (
		purple = "#422186"
		dark   = "#33004c"
		grey   = "#6b6773"
		light  = "#a29fab"
		red    = "#b3261e"
	)
	var body string
	if kind == "gate" {
		fill, stroke := "none", dark
		switch status {
		case "done":
			fill = dark
		case "blocked":
			stroke = red
		case "dropped", "later":
			stroke = light
		}
		body = `<path d="M7 1.4 12.6 7 7 12.6 1.4 7Z" fill="` + fill + `" stroke="` + stroke + `" stroke-width="1.4"/>`
		if status == "doing" {
			body += `<path d="M7 1.4 1.4 7 7 12.6Z" fill="` + dark + `"/>`
		}
	} else {
		switch status {
		case "done":
			body = `<rect x="1.5" y="1.5" width="11" height="11" fill="` + purple + `"/>` +
				`<path d="M4 7.2 6.1 9.3 10.2 4.8" fill="none" stroke="#fff" stroke-width="1.6"/>`
		case "doing":
			body = `<rect x="1.5" y="1.5" width="11" height="11" fill="none" stroke="` + purple + `" stroke-width="1.4"/>` +
				`<rect x="1.5" y="1.5" width="5.5" height="11" fill="` + purple + `"/>`
		case "blocked":
			body = `<circle cx="7" cy="7" r="5.4" fill="none" stroke="` + red + `" stroke-width="1.4"/>` +
				`<path d="M3.2 10.8 10.8 3.2" stroke="` + red + `" stroke-width="1.4"/>`
		case "dropped":
			body = `<rect x="1.5" y="1.5" width="11" height="11" fill="none" stroke="` + light + `" stroke-width="1.2"/>` +
				`<path d="M4.2 4.2 9.8 9.8M9.8 4.2 4.2 9.8" stroke="` + light + `" stroke-width="1.4"/>`
		case "later":
			body = `<circle cx="7" cy="7" r="2" fill="` + light + `"/>`
		default:
			body = `<rect x="1.5" y="1.5" width="11" height="11" fill="none" stroke="` + grey + `" stroke-width="1.2"/>`
		}
	}
	return template.HTML(`<svg class="gl" viewBox="0 0 14 14" width="14" height="14" aria-hidden="true">` + body + `</svg>`)
}

func searchText(r *Row) string {
	return strings.ToLower(strings.Join([]string{r.ID, r.Title, r.DoneWhen, r.Evidence, r.Notes,
		r.Owner, r.Status}, " "))
}

// stateText and eventText are the page's words for a review.
func stateText(s review.State) string {
	return map[review.State]string{
		review.StateWaiting:  "waits for your decision",
		review.StateApproved: "approved",
		review.StateOutdated: "approved, but edited since: look again",
		review.StateChanges:  "changes requested",
		review.StateAttached: "attached, nothing asked",
	}[s]
}

func eventText(e review.Event) string {
	return map[review.Event]string{
		review.EventRequest: "asked for a review",
		review.EventAttach:  "attached",
		review.EventApprove: "approved",
		review.EventChanges: "requested changes",
		review.EventComment: "commented",
	}[e]
}

func splitNotes(s string) []string {
	if s == "" {
		return nil
	}
	parts := strings.Split(s, " | ")
	for i := range parts {
		parts[i] = strings.TrimSpace(parts[i])
	}
	return parts
}

func serve(cfg config) error {
	if _, err := os.Stat(cfg.csvPath); err != nil {
		return err
	}
	pageSrc, err := webFS.ReadFile("web/page.html")
	if err != nil {
		return err
	}
	appJS, err := webFS.ReadFile("web/app.js")
	if err != nil {
		return err
	}
	tmpl := template.Must(template.New("page").Funcs(funcs).Parse(string(pageSrc)))
	reviewSrc, err := webFS.ReadFile("web/review.html")
	if err != nil {
		return err
	}
	reviewCSS, err := webFS.ReadFile("web/review.css")
	if err != nil {
		return err
	}
	st := &store{cfg: cfg}
	reviews, err := newReviewHandler(cfg, st, template.Must(template.New("review").Funcs(funcs).Parse(string(reviewSrc))))
	if err != nil {
		return err
	}
	boardSrc, err := webFS.ReadFile("web/board.html")
	if err != nil {
		return err
	}

	mux := http.NewServeMux()
	reviews.routes(mux)
	newBoardHandler(cfg, st, reviews, template.Must(template.New("board").Funcs(funcs).Parse(string(boardSrc)))).routes(mux)
	mux.HandleFunc("/static/review.css", func(w http.ResponseWriter, _ *http.Request) {
		w.Header().Set(headerType, "text/css; charset=utf-8")
		w.Header().Set(headerCache, noCache)
		_, _ = w.Write(reviewCSS)
	})
	mux.HandleFunc("/healthz", func(w http.ResponseWriter, r *http.Request) {
		_, _ = w.Write([]byte("ok\n"))
	})
	mux.HandleFunc("/favicon.ico", func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusNoContent)
	})
	mux.HandleFunc("/static/app.js", func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set(headerType, "text/javascript; charset=utf-8")
		w.Header().Set(headerCache, noCache)
		_, _ = w.Write(appJS)
	})
	mux.HandleFunc("/api/version", func(w http.ResponseWriter, r *http.Request) {
		p, mod, err := st.get()
		if err != nil {
			http.Error(w, "plan unavailable", http.StatusServiceUnavailable)
			return
		}
		writeJSON(w, map[string]any{"version": pageVersion(p, reviews, screenshots(cfg, p)), "modified": mod.Format(time.RFC3339)})
	})
	mux.HandleFunc("/api/plan", func(w http.ResponseWriter, r *http.Request) {
		p, mod, err := st.get()
		if err != nil {
			http.Error(w, "plan unavailable", http.StatusServiceUnavailable)
			return
		}
		type trackSum struct {
			ID     string `json:"id"`
			Title  string `json:"title"`
			Counts Counts `json:"counts"`
			Pct    int    `json:"percent"`
		}
		var ts []trackSum
		for _, t := range p.Tracks {
			ts = append(ts, trackSum{t.Row.ID, t.Row.Title, t.Counts, t.Counts.Percent()})
		}
		writeJSON(w, map[string]any{
			"version": p.Version, "modified": mod.Format(time.RFC3339),
			"counts": p.Counts, "percent": p.Counts.Percent(), "tracks": ts,
			"rows": p.Rows, "errors": p.Errors, "warnings": p.Warnings,
		})
	})
	// The plan as a tree, with the reviews and the screenshots: the panel's
	// first page until the board took its place (2026-12-29).
	mux.HandleFunc("GET /tree", func(w http.ResponseWriter, r *http.Request) {
		p, mod, err := st.get()
		if err != nil {
			http.Error(w, "plan unavailable: "+err.Error(), http.StatusServiceUnavailable)
			return
		}
		d := pageData{
			Title: cfg.title, Plan: p, Path: cfg.csvPath,
			Modified: mod.Local().Format("2006-01-02 15:04"),
			Doing:    p.Filter(func(r *Row) bool { return r.Status == "doing" }),
			Blocked:  p.Filter(func(r *Row) bool { return r.Status == "blocked" }),
			Owners:   cfg.owners, Statuses: Statuses, Reviewer: cfg.reviewer,
			Shots: screenshots(cfg, p),
		}
		d.Version = pageVersion(p, reviews, d.Shots)
		if d.Waiting, d.AtBoard, err = reviews.waiting(); err != nil {
			log.Printf("review log: %v", err)
			d.ReviewError = err.Error()
		}
		ready := p.Filter(func(r *Row) bool { return r.Ready })
		if len(ready) > cfg.ready {
			d.ReadyMore = len(ready) - cfg.ready
			ready = ready[:cfg.ready]
		}
		d.Ready = ready
		for _, t := range p.Tracks {
			for _, g := range t.Gates {
				d.Gates = append(d.Gates, gateView{g, p.DepsDone(g), len(g.Deps)})
			}
		}
		if cfg.git {
			d.Commits = gitLog(r.Context(), cfg.csvPath, 12)
		}
		var buf strings.Builder
		if err := tmpl.Execute(&buf, d); err != nil {
			log.Printf("render: %v", err)
			http.Error(w, "render failed", http.StatusInternalServerError)
			return
		}
		w.Header().Set(headerType, "text/html; charset=utf-8")
		w.Header().Set(headerCache, "no-store")
		_, _ = w.Write([]byte(buf.String()))
	})

	srv := &http.Server{
		Addr:              cfg.listen,
		Handler:           secure(onlyFrom(cfg.allowed, onlyThisHost(cfg, auth(cfg.token, mux)))),
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       10 * time.Second,
		WriteTimeout:      15 * time.Second,
		IdleTimeout:       60 * time.Second,
	}
	host, _, _ := net.SplitHostPort(cfg.listen)
	if cfg.token == "" && !isLoopback(host) {
		log.Printf("WARNING: listening on %s without a token; anyone who can reach it can read the plan", cfg.listen)
	}
	log.Printf("planview serving %s on http://%s/ (auth: %v)", cfg.csvPath, cfg.listen, cfg.token != "")
	err = srv.ListenAndServe()
	if errors.Is(err, http.ErrServerClosed) {
		return nil
	}
	return err
}

// staticFile serves one embedded file of the page, by its kind.
func staticFile(path string) http.HandlerFunc {
	kind := map[bool]string{true: "text/css; charset=utf-8", false: "text/javascript; charset=utf-8"}[strings.HasSuffix(path, ".css")]
	return func(w http.ResponseWriter, _ *http.Request) {
		data, err := webFS.ReadFile(path)
		if err != nil {
			http.Error(w, "not found", http.StatusNotFound)
			return
		}
		w.Header().Set(headerType, kind)
		w.Header().Set(headerCache, noCache)
		_, _ = w.Write(data)
	}
}

// pageVersion changes when the plan does, or a review: the open dashboard then reloads.
func pageVersion(p *Plan, h *reviewHandler, shots []shotView) string {
	entries, err := h.service.Items()
	if err != nil {
		return p.Version + "-unreadable"
	}
	n := 0
	for _, i := range entries {
		n += len(i.History)
		if i.Waiting() {
			n += 1 << 20 // a document edited after its approval waits again, without an entry
		}
	}
	return fmt.Sprintf("%s-%x-%s", p.Version, n, shotsSignature(shots)) // a picture added or replaced reloads the page
}

func isLoopback(host string) bool {
	if host == "localhost" {
		return true
	}
	ip := net.ParseIP(host)
	return ip != nil && ip.IsLoopback()
}

func writeJSON(w http.ResponseWriter, v any) {
	w.Header().Set(headerType, "application/json")
	w.Header().Set(headerCache, "no-store")
	enc := json.NewEncoder(w)
	enc.SetIndent("", "  ")
	_ = enc.Encode(v) // the client went away
}

func secure(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Content-Security-Policy", "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'; form-action 'self'")
		h.Set("X-Content-Type-Options", "nosniff")
		// Not no-referrer: a browser then sends a form with "Origin: null", and the review page
		// could not tell its own form from another site's.
		h.Set("Referrer-Policy", "same-origin")
		h.Set("X-Frame-Options", "DENY")
		action := r.Method == http.MethodPost && (strings.HasPrefix(r.URL.Path, "/review-") || strings.HasPrefix(r.URL.Path, "/board-"))
		if r.Method != http.MethodGet && r.Method != http.MethodHead && !action {
			http.Error(w, "read-only", http.StatusMethodNotAllowed)
			return
		}
		next.ServeHTTP(w, r)
	})
}

// auth accepts the token as a Bearer header, a cookie, or once as ?token= (which sets the cookie).
func auth(token string, next http.Handler) http.Handler {
	if token == "" {
		return next
	}
	ok := func(v string) bool { return subtle.ConstantTimeCompare([]byte(v), []byte(token)) == 1 }
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/healthz" {
			next.ServeHTTP(w, r)
			return
		}
		if b, found := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer "); found && ok(b) {
			next.ServeHTTP(w, r)
			return
		}
		if c, err := r.Cookie(cookieName); err == nil && ok(c.Value) {
			next.ServeHTTP(w, r)
			return
		}
		if q := r.URL.Query().Get("token"); q != "" && ok(q) {
			http.SetCookie(w, &http.Cookie{Name: cookieName, Value: token, Path: "/", HttpOnly: true,
				SameSite: http.SameSiteStrictMode, Secure: r.TLS != nil || r.Header.Get("X-Forwarded-Proto") == "https",
				MaxAge: 30 * 24 * 3600})
			// Relative Location keeps working behind a reverse proxy that strips a path prefix.
			qs := r.URL.Query()
			qs.Del("token")
			loc := "./" + path.Base("/"+strings.TrimSuffix(r.URL.Path, "/"))
			if r.URL.Path == "/" || strings.HasSuffix(r.URL.Path, "/") {
				loc = "./"
			}
			if enc := qs.Encode(); enc != "" {
				loc += "?" + enc
			}
			w.Header().Set("Location", loc)
			w.WriteHeader(http.StatusSeeOther)
			return
		}
		w.Header().Set("WWW-Authenticate", `Bearer realm="planview"`)
		http.Error(w, "unauthorized: open once with ?token=...", http.StatusUnauthorized)
	})
}
