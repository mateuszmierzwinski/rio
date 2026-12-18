package api

import (
	"bytes"
	"io/fs"
	"log/slog"
	"net/http"
	"path"
	"strings"
	"time"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// The panel's pages. Every app page is the same shell (app.html), which
// builds the page in the browser from the JSON API; the sign-in and setup
// pages share login.html.
var (
	appPages   = []string{"/", "/drives", "/shares", "/users", "/protocols", "/files", "/account", "/watch"}
	loginPages = []string{loginPage, setupPage}
)

// staticTypes are the asset types the panel ships.
var staticTypes = map[string]string{
	".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".svg": "image/svg+xml",
	".woff2": "font/woff2", ".txt": typeText,
}

// pagesController serves the pages, the static assets and /healthz.
type pagesController struct {
	accounts accounts.Service
	sessions sessions.Store
	web      fs.FS
	appHTML  []byte
	login    []byte
	log      *slog.Logger
}

// newPagesController reads the two page shells once.
func newPagesController(d Deps) (*pagesController, error) {
	app, err := fs.ReadFile(d.Web, "app.html")
	if err != nil {
		return nil, err
	}
	login, err := fs.ReadFile(d.Web, "login.html")
	if err != nil {
		return nil, err
	}
	return &pagesController{accounts: d.Accounts, sessions: d.Sessions, web: d.Web, appHTML: app, login: login, log: d.Log}, nil
}

func (p *pagesController) Register(g Groups) {
	for _, route := range appPages {
		g.Public.GET(route, p.app)
	}
	for _, route := range loginPages {
		g.Public.GET(route, p.signIn)
	}
	g.Public.GET("/static/*file", p.static)
	g.Public.GET("/healthz", p.health)
}

// app serves the shell to a signed-in user; anyone else is sent to setup
// (no administrator yet) or to sign in.
func (p *pagesController) app(c *gin.Context) {
	if p.accounts.NeedsSetup() {
		c.Redirect(http.StatusSeeOther, setupPage)
		return
	}
	if _, ok := sessionPrincipal(c, p.sessions, p.accounts); !ok {
		c.Redirect(http.StatusSeeOther, loginPage)
		return
	}
	c.Data(http.StatusOK, "text/html; charset=utf-8", p.appHTML)
}

// signIn serves login.html at the one of /setup and /login that applies.
func (p *pagesController) signIn(c *gin.Context) {
	needs := p.accounts.NeedsSetup()
	switch {
	case needs && c.Request.URL.Path != setupPage:
		c.Redirect(http.StatusSeeOther, setupPage)
	case !needs && c.Request.URL.Path == setupPage:
		c.Redirect(http.StatusSeeOther, loginPage)
	default:
		c.Data(http.StatusOK, "text/html; charset=utf-8", p.login)
	}
}

// static serves an embedded asset. Directories are not listed and only the
// known asset types are served.
func (p *pagesController) static(c *gin.Context) {
	name := "static/" + strings.TrimPrefix(path.Clean(c.Param("file")), "/")
	ctype, ok := staticTypes[path.Ext(name)]
	data, err := fs.ReadFile(p.web, name)
	if !ok || err != nil {
		writeError(c, p.log, ErrNotFound)
		return
	}
	c.Header("Content-Type", ctype)
	c.Header(headerCacheControl, "public, max-age=300")
	http.ServeContent(c.Writer, c.Request, name, time.Time{}, bytes.NewReader(data))
}

// health is the liveness check. It says nothing else (no version: Rule 28.3).
func (p *pagesController) health(c *gin.Context) {
	c.Data(http.StatusOK, typeText, []byte("ok\n"))
}
