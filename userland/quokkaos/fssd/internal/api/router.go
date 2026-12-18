package api

import (
	"net/http"

	"github.com/gin-gonic/gin"
)

// NewRouter is the panel's handler: security headers and the CSRF guard
// on everything, then each domain's controller on the groups it needs.
func NewRouter(d Deps) (http.Handler, error) {
	gin.SetMode(gin.ReleaseMode)
	r := gin.New()
	r.RedirectTrailingSlash = false
	r.RedirectFixedPath = false
	r.HandleMethodNotAllowed = false
	if err := r.SetTrustedProxies(nil); err != nil {
		return nil, err
	}
	r.Use(recovery(d.Log), securityHeaders, csrfGuard(d.Log))
	r.NoRoute(notFound(d.Log))
	pages, err := newPagesController(d)
	if err != nil {
		return nil, err
	}
	session := r.Group("", requireSession(d.Sessions, d.Accounts, d.Log))
	g := Groups{Public: r, Session: session, Admin: session.Group("", requireAdmin(d.Log))}
	for _, ctl := range controllers(d, pages) {
		ctl.Register(g)
	}
	return r, nil
}

// controllers is every domain's controller.
func controllers(d Deps, pages Controller) []Controller {
	return []Controller{
		pages,
		&setupController{accounts: d.Accounts, sessions: d.Sessions, log: d.Log},
		&sessionController{auth: d.Auth, accounts: d.Accounts, sessions: d.Sessions, log: d.Log},
		&accountController{accounts: d.Accounts, sessions: d.Sessions, log: d.Log},
		&usersController{accounts: d.Accounts, sessions: d.Sessions, log: d.Log},
		&drivesController{drives: d.Drives, shares: d.Shares, log: d.Log},
		&sharesController{shares: d.Shares, log: d.Log},
		&protocolsController{protocols: d.Protocols, status: d.Status, log: d.Log},
		&dashboardController{drives: d.Drives, protocols: d.Protocols, status: d.Status, shares: d.Shares, files: d.Files, log: d.Log},
		&filesController{files: d.Files, log: d.Log},
		&uploadsController{uploads: d.Uploads, chunkSize: d.ChunkSize, log: d.Log},
	}
}
