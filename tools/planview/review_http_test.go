// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"html/template"
	"mime/multipart"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

const testPlan = `id,kind,parent,title,done_when,depends_on,owner,size,status,started,finished,evidence,notes
K,track,,Kernel,,,,,,,,,
K2,task,K,Areas,,,,,,,,,
K2.1,sub,K2,"Design note",Approved,,both,S,doing,2026-12-19,,,
K2.2,sub,K2,"Heard at the jack",Heard,,both,S,doing,2026-12-19,,,
`

// panel is a repository with a plan and one document, and the panel over it.
type panel struct {
	t       *testing.T
	root    string
	h       http.Handler
	csrf    string
	reviews *reviewHandler
}

const panelHost = "127.0.0.1:8088"

func newPanel(t *testing.T, change func(*config)) *panel {
	t.Helper()
	root := t.TempDir()
	for name, text := range map[string]string{"docs/plan/devplan.csv": testPlan, "docs/areas.md": "# Areas\n\nFour <b>decisions</b>.\n", "binnacletoken.txt": "secret"} {
		p := filepath.Join(root, name)
		_ = os.MkdirAll(filepath.Dir(p), 0o755)
		if err := os.WriteFile(p, []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	cfg := config{csvPath: filepath.Join(root, "docs/plan/devplan.csv"), listen: panelHost, owners: []string{"claude", "matt", "both"}, reviewer: "matt", title: "RIO", ready: 5}
	if change != nil {
		change(&cfg)
	}
	src, err := webFS.ReadFile("web/review.html")
	if err != nil {
		t.Fatal(err)
	}
	h, err := newReviewHandler(cfg, &store{cfg: cfg}, template.Must(template.New("review").Funcs(funcs).Parse(string(src))))
	if err != nil {
		t.Fatal(err)
	}
	mux := http.NewServeMux()
	h.routes(mux)
	boardSrc, err := webFS.ReadFile("web/board.html")
	if err != nil {
		t.Fatal(err)
	}
	newBoardHandler(cfg, &store{cfg: cfg}, h, template.Must(template.New("board").Funcs(funcs).Parse(string(boardSrc)))).routes(mux)
	if rc := runRequest(cfg, "claude", "K2.1", "docs/areas.md", "four decisions", false); rc != 0 {
		t.Fatalf("request: %d", rc)
	}
	return &panel{t, root, secure(onlyThisHost(cfg, auth(cfg.token, mux))), h.csrf, h}
}

func (p *panel) do(r *http.Request) *httptest.ResponseRecorder {
	if r.Host == "example.com" { // httptest's default
		r.Host = panelHost
	}
	w := httptest.NewRecorder()
	p.h.ServeHTTP(w, r)
	return w
}

func (p *panel) get(path string) *httptest.ResponseRecorder {
	return p.do(httptest.NewRequest(http.MethodGet, path, nil))
}

func (p *panel) post(path string, form url.Values, change func(*http.Request)) *httptest.ResponseRecorder {
	r := httptest.NewRequest(http.MethodPost, path, strings.NewReader(form.Encode()))
	r.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	r.Header.Set("Origin", "http://"+panelHost)
	r.Header.Set("Sec-Fetch-Site", "same-origin")
	if change != nil {
		change(r)
	}
	return p.do(r)
}

var shaRe = regexp.MustCompile(`name="sha" value="([0-9a-f]{64})"`)

// approval is the form as the page has it now.
func (p *panel) approval() url.Values {
	p.t.Helper()
	m := shaRe.FindStringSubmatch(p.get("/review?row=K2.1").Body.String())
	if m == nil {
		p.t.Fatal("the page has no decision form")
	}
	return url.Values{"csrf": {p.csrf}, "row": {"K2.1"}, "doc": {"docs/areas.md"}, "sha": {m[1]}, "decision": {"approve"}}
}

func (p *panel) log() string {
	data, _ := os.ReadFile(filepath.Join(p.root, "docs/plan/reviews.csv"))
	return string(data)
}

func TestReviewInTheBrowser(t *testing.T) {
	p := newPanel(t, nil)
	page := p.get("/review?row=K2.1").Body.String()
	for _, want := range []string{"four decisions", "Four &lt;b&gt;decisions&lt;/b&gt;", "waits for your decision", "Approve</button>"} {
		if !strings.Contains(page, want) {
			t.Errorf("the page lacks %q", want)
		}
	}
	form := p.approval()
	form.Set("text", "go on | with 32 MiB\nthanks")
	w := p.post("/review-decide", form, nil)
	if w.Code != http.StatusSeeOther || w.Header().Get("Location") != "review?doc=docs%2Fareas.md&row=K2.1" {
		t.Fatalf("%d %q %s", w.Code, w.Header().Get("Location"), w.Body)
	}
	if !strings.Contains(p.log(), ",K2.1,approve,docs/areas.md,"+form.Get("sha")+",matt,") {
		t.Errorf("log:\n%s", p.log())
	}
	plan, _ := os.ReadFile(filepath.Join(p.root, "docs/plan/devplan.csv"))
	if !strings.Contains(string(plan), "(matt, panel) APPROVED docs/areas.md @"+form.Get("sha")[:8]+": go on / with 32 MiB thanks") {
		t.Errorf("plan:\n%s", plan)
	}
	if q := Parse(plan, []string{"claude", "matt", "both"}); len(q.Errors) > 0 || q.ByID["K2.1"].Status != "doing" {
		t.Errorf("errors %v, status %s", q.Errors, q.ByID["K2.1"].Status)
	}
	if page = p.get("/review?row=K2.1").Body.String(); !strings.Contains(page, `s-approved">approved<`) {
		t.Error("the page does not say approved")
	}
}

func TestARefusedDecisionKeepsTheComment(t *testing.T) {
	p := newPanel(t, nil)
	form := p.approval()
	form.Set("text", "a long thought")
	if err := os.WriteFile(filepath.Join(p.root, "docs/areas.md"), []byte("other"), 0o644); err != nil {
		t.Fatal(err)
	}
	w := p.post("/review-decide", form, nil)
	if body := w.Body.String(); w.Code != http.StatusConflict || !strings.Contains(body, "changed while you were reading") || !strings.Contains(body, ">a long thought</textarea>") {
		t.Errorf("%d %s", w.Code, body)
	}
	if strings.Contains(p.log(), "approve") {
		t.Error("it was recorded")
	}
}

func TestAttachAndUploadInTheBrowser(t *testing.T) {
	p := newPanel(t, nil)
	w := p.post("/review-attach", url.Values{"csrf": {p.csrf}, "row": {"K2.1"}, "doc": {"docs/plan/devplan.csv"}}, nil)
	if w.Code != http.StatusSeeOther {
		t.Fatalf("attach: %d %s", w.Code, w.Body)
	}
	var body bytes.Buffer
	m := multipart.NewWriter(&body)
	_ = m.WriteField("csrf", p.csrf)
	_ = m.WriteField("row", "K2.1")
	f, _ := m.CreateFormFile("file", `C:\Users\x\my notes (1).md`)
	_, _ = f.Write([]byte("# mine"))
	_ = m.Close()
	r := httptest.NewRequest(http.MethodPost, "/review-upload", &body)
	r.Header.Set("Content-Type", m.FormDataContentType())
	if w = p.do(r); w.Code != http.StatusSeeOther {
		t.Fatalf("upload: %d %s", w.Code, w.Body)
	}
	if got := p.get("/doc?path=docs/plan/attachments/K2.1/my-notes--1-.md"); got.Code != http.StatusOK || got.Body.String() != "# mine" {
		t.Errorf("%d %s", got.Code, got.Body)
	}
}

func TestNoSuchRow(t *testing.T) {
	if w := newPanel(t, nil).get("/review?row=Z9"); w.Code != http.StatusNotFound {
		t.Errorf("%d", w.Code)
	}
}

// ── CVE regression (Rule 25): a local web panel that takes decisions. The
// classes are CSRF and DNS rebinding against services on loopback
// (CVE-2018-5702 Transmission, CVE-2025-49596 MCP Inspector and their like),
// path traversal, stored XSS through documents, and reading secrets.

func TestCVEAnotherSiteCannotDecide(t *testing.T) {
	p := newPanel(t, nil)
	good := p.approval()
	noToken := url.Values{}
	for k, v := range good {
		noToken[k] = v
	}
	noToken.Del("csrf")
	for name, c := range map[string]struct {
		form   url.Values
		change func(*http.Request)
	}{
		"no token":           {noToken, nil},
		"foreign origin":     {good, func(r *http.Request) { r.Header.Set("Origin", "https://evil.example") }},
		"null origin":        {good, func(r *http.Request) { r.Header.Set("Origin", "null") }},
		"cross-site fetch":   {good, func(r *http.Request) { r.Header.Set("Sec-Fetch-Site", "cross-site") }},
		"another local port": {good, func(r *http.Request) { r.Header.Set("Sec-Fetch-Site", "same-site") }},
		"a rebound name": {good, func(r *http.Request) {
			r.Host = "evil.example:8088"
			r.Header.Set("Origin", "http://evil.example:8088")
		}},
	} {
		if w := p.post("/review-decide", c.form, c.change); w.Code != http.StatusForbidden && w.Code != http.StatusMisdirectedRequest {
			t.Errorf("%s: %d", name, w.Code)
		}
	}
	if strings.Contains(p.log(), "approve") {
		t.Error("a forged decision was recorded")
	}
	r := httptest.NewRequest(http.MethodGet, "/review?row=K2.1", nil)
	r.Host = "evil.example:8088"
	if w := p.do(r); w.Code != http.StatusMisdirectedRequest || strings.Contains(w.Body.String(), p.csrf) {
		t.Errorf("a rebound name read the page: %d", w.Code)
	}
}

func TestCVEReadOnlyBeyondThisMachineWithoutAToken(t *testing.T) {
	p := newPanel(t, func(c *config) { c.listen = "0.0.0.0:8088" })
	if w := p.post("/review-decide", url.Values{"csrf": {p.csrf}, "row": {"K2.1"}}, nil); w.Code != http.StatusForbidden {
		t.Errorf("%d", w.Code)
	}
	if strings.Contains(p.get("/review?row=K2.1").Body.String(), "review-decide") {
		t.Error("the form is offered")
	}
	p = newPanel(t, func(c *config) { c.listen, c.token = "0.0.0.0:8088", "t" })
	if w := p.get("/review?row=K2.1"); w.Code != http.StatusUnauthorized {
		t.Errorf("without the token: %d", w.Code)
	}
}

func TestCVENoPathLeavesTheDocuments(t *testing.T) {
	p := newPanel(t, nil)
	for _, path := range []string{"binnacletoken.txt", "../../etc/passwd", "docs/../binnacletoken.txt", "/etc/passwd", "docs/%2e%2e/binnacletoken.txt", ""} {
		if w := p.get("/doc?path=" + url.QueryEscape(path)); w.Code != http.StatusNotFound || strings.Contains(w.Body.String(), "secret") {
			t.Errorf("%q: %d", path, w.Code)
		}
		if w := p.post("/review-attach", url.Values{"csrf": {p.csrf}, "row": {"K2.1"}, "doc": {path}}, nil); w.Code != http.StatusConflict {
			t.Errorf("attach %q: %d", path, w.Code)
		}
	}
}

func TestCVEDocumentsAreNeverRun(t *testing.T) {
	p := newPanel(t, nil)
	evil := "<script>alert(1)</script>\n\n[x](javascript:alert(1))\n"
	if err := os.WriteFile(filepath.Join(p.root, "docs/areas.md"), []byte(evil), 0o644); err != nil {
		t.Fatal(err)
	}
	w := p.get("/review?row=K2.1")
	if body := w.Body.String(); strings.Contains(body, "<script") || strings.Contains(body, `href="javascript`) {
		t.Errorf("the document is markup: %s", body)
	}
	if csp := w.Header().Get("Content-Security-Policy"); !strings.Contains(csp, "script-src 'self'") || !strings.Contains(csp, "form-action 'self'") {
		t.Errorf("csp = %q", csp)
	}
	w = p.get("/doc?path=docs/areas.md")
	if w.Header().Get("Content-Type") != "text/plain; charset=utf-8" || w.Header().Get("X-Content-Type-Options") != "nosniff" {
		t.Errorf("headers = %v", w.Header())
	}
}

func TestCVEOversizedForm(t *testing.T) {
	p := newPanel(t, nil)
	if w := p.post("/review-attach", url.Values{"csrf": {p.csrf}, "row": {"K2.1"}, "text": {strings.Repeat("x", maxForm+1)}}, nil); w.Code != http.StatusBadRequest {
		t.Errorf("%d", w.Code)
	}
}

func TestOnlyTheReviewTakesAPost(t *testing.T) {
	p := newPanel(t, nil)
	for _, path := range []string{"/", "/review", "/api/plan", "/doc"} {
		if w := p.post(path, url.Values{}, nil); w.Code != http.StatusMethodNotAllowed {
			t.Errorf("POST %s: %d", path, w.Code)
		}
	}
}

// A check by hand at the board waits apart from the decisions, and leaves
// them where they were.
func TestACheckAtTheBoardIsListedApart(t *testing.T) {
	p := newPanel(t, nil)
	cfg := p.reviews.store.cfg
	if rc := runRequest(cfg, "claude", "K2.2", "", "listen at the jack", true); rc != 0 {
		t.Fatalf("request: %d", rc)
	}
	decide, atBoard, err := p.reviews.waiting()
	if err != nil || len(decide) != 1 || decide[0].Row != "K2.1" || len(atBoard) != 1 || atBoard[0].Row != "K2.2" {
		t.Fatalf("decide %+v, at the board %+v, %v", decide, atBoard, err)
	}
	if !strings.Contains(p.log(), ",K2.2,atboard,,") {
		t.Errorf("log:\n%s", p.log())
	}
}

func TestACheckAtTheBoardNeedsSomethingToCheck(t *testing.T) {
	p := newPanel(t, nil)
	if rc := runRequest(p.reviews.store.cfg, "claude", "K2.2", "", "  ", true); rc == 0 {
		t.Error("an empty check was taken")
	}
}

// A screenshot from the dashboard that the row does not have yet: shown, not
// another of the row's documents, and a comment attaches it with the comment.
func TestCommentOnAScreenshotTheRowDoesNotHave(t *testing.T) {
	p := newPanel(t, nil)
	shot := filepath.Join(p.root, "refs", "ui", "desk.png")
	_ = os.MkdirAll(filepath.Dir(shot), 0o755)
	if err := os.WriteFile(shot, []byte("\x89PNG"), 0o644); err != nil {
		t.Fatal(err)
	}
	page := p.get("/review?row=K2.1&doc=refs/ui/desk.png").Body.String()
	if !strings.Contains(page, `<img src="doc?path=refs%2Fui%2Fdesk.png"`) || strings.Contains(page, "Four <b>") ||
		!strings.Contains(page, `action="review-attach"`) || strings.Contains(page, `value="approve"`) {
		t.Fatalf("the picture is not what is shown, or the form is the wrong one:\n%s", page)
	}
	w := p.post("/review-attach", url.Values{"csrf": {p.csrf}, "row": {"K2.1"}, "doc": {"refs/ui/desk.png"},
		"text": {"the tab's corner is too round"}}, nil)
	if w.Code != http.StatusSeeOther {
		t.Fatalf("comment: %d %s", w.Code, w.Body)
	}
	page = p.get("/review?row=K2.1&doc=refs/ui/desk.png").Body.String()
	if !strings.Contains(page, "the tab&#39;s corner is too round") || !strings.Contains(page, `value="approve"`) {
		t.Errorf("after the comment, the picture's history and decision are not there:\n%s", page)
	}
}
