package api

import (
	"log/slog"
	"net/http"
	"strings"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// Headers and limits every response and request is held to.
const (
	// panelCSP: nothing but this origin's own files; no inline script or
	// style, no framing, no plugins, forms post only here.
	panelCSP = "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; " +
		"media-src 'self'; font-src 'self'; connect-src 'self'; object-src 'none'; base-uri 'none'; " +
		"form-action 'self'; frame-ancestors 'none'"
	// fileCSP: a served file is a sandboxed document of no origin that may
	// load nothing — even a browser that ignored the attachment disposition
	// could not run it against the panel.
	fileCSP = "sandbox; default-src 'none'; img-src 'self'; media-src 'self'; style-src 'unsafe-inline'"
	// csrfHeader must accompany every state-changing request: a cross-site
	// form cannot set it, and a cross-site fetch that sets it is preflighted
	// and refused (no CORS is ever granted).
	csrfHeader    = "X-FSSD"
	maxJSONBody   = 1 << 20
	principalKey  = "fssd.principal"
	sessionCookie = "fssd_session"
	filesPrefix   = "/files/"
	apiPrefix     = "/api/"
)

// Header names and media types set in more than one place.
const (
	headerCSP          = "Content-Security-Policy"
	headerCacheControl = "Cache-Control"
	typeOgg            = "audio/ogg"
	typeText           = "text/plain; charset=utf-8"
)

// Routes registered for more than one method, and the pages redirected to.
const (
	filesRoute   = "/files/:share/*path"
	sessionRoute = "/api/session"
	uploadRoute  = "/api/uploads/:id"
	loginPage    = "/login"
	setupPage    = "/setup"
)

// securityHeaders sets the headers every response carries.
func securityHeaders(c *gin.Context) {
	h := c.Writer.Header()
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("Referrer-Policy", "no-referrer")
	h.Set("X-Frame-Options", "DENY")
	h.Set("Cross-Origin-Opener-Policy", "same-origin")
	h.Set("Cross-Origin-Resource-Policy", "same-origin")
	p := c.Request.URL.Path
	switch {
	case strings.HasPrefix(p, filesPrefix):
		h.Set(headerCSP, fileCSP)
		h.Set(headerCacheControl, "private, no-store")
	case strings.HasPrefix(p, apiPrefix):
		h.Set(headerCSP, panelCSP)
		h.Set(headerCacheControl, "no-store")
	default:
		h.Set(headerCSP, panelCSP)
		h.Set(headerCacheControl, "no-cache")
	}
	c.Next()
}

// csrfGuard refuses a state-changing request without the X-FSSD header or
// from another origin (Origin, else Referer, when the browser sent one).
func csrfGuard(log *slog.Logger) gin.HandlerFunc {
	return func(c *gin.Context) {
		if safeMethod(c.Request.Method) {
			c.Next()
			return
		}
		r := c.Request
		origin, referer := r.Header.Get("Origin"), r.Header.Get("Referer")
		bad := r.Header.Get(csrfHeader) != "1" ||
			(origin != "" && !sameOrigin(origin, r.Host)) ||
			(origin == "" && referer != "" && !sameOrigin(referer, r.Host))
		if bad {
			writeError(c, log, ErrCSRF)
			return
		}
		c.Next()
	}
}

// safeMethod reports whether a method changes nothing.
func safeMethod(m string) bool {
	return m == http.MethodGet || m == http.MethodHead || m == http.MethodOptions
}

// requireSession resolves the session cookie to the user it belongs to.
// The user is looked up again on every request, so a deleted user's or a
// demoted admin's old session carries nothing they no longer have.
func requireSession(store sessions.Store, users accounts.Service, log *slog.Logger) gin.HandlerFunc {
	return func(c *gin.Context) {
		p, ok := sessionPrincipal(c, store, users)
		if !ok {
			writeError(c, log, ErrUnauthenticated)
			return
		}
		c.Set(principalKey, p)
		c.Next()
	}
}

// sessionPrincipal is the signed-in user behind the request's cookie.
func sessionPrincipal(c *gin.Context, store sessions.Store, users accounts.Service) (auth.Principal, bool) {
	token, err := c.Cookie(sessionCookie)
	if err != nil {
		return auth.Principal{}, false
	}
	name, ok := store.Lookup(token)
	if !ok {
		return auth.Principal{}, false
	}
	u, ok := users.Get(name)
	if !ok {
		store.Delete(token)
		return auth.Principal{}, false
	}
	return auth.Principal{User: u.Name, Admin: u.Admin}, true
}

// requireAdmin refuses a signed-in user who is not an administrator.
func requireAdmin(log *slog.Logger) gin.HandlerFunc {
	return func(c *gin.Context) {
		if !principalOf(c).Admin {
			writeError(c, log, ErrForbidden)
			return
		}
		c.Next()
	}
}

// principalOf is the signed-in user requireSession found.
func principalOf(c *gin.Context) auth.Principal {
	v, ok := c.Get(principalKey)
	if !ok {
		return auth.Principal{}
	}
	p, _ := v.(auth.Principal)
	return p
}

// readJSON decodes a request body of at most maxJSONBody bytes into v.
func readJSON(c *gin.Context, v any) error {
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, maxJSONBody)
	return decodeJSON(c.Request.Body, v)
}

// recovery answers a panic as a generic 500, logging only that it happened.
func recovery(log *slog.Logger) gin.HandlerFunc {
	return gin.CustomRecoveryWithWriter(nil, func(c *gin.Context, _ any) {
		log.Error("panic in request", "route", c.FullPath())
		writeError(c, log, ErrInternal)
	})
}

// notFound answers an unknown route.
func notFound(log *slog.Logger) gin.HandlerFunc {
	return func(c *gin.Context) { writeError(c, log, ErrNotFound) }
}
