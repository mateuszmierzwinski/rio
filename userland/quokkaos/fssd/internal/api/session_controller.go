package api

import (
	"errors"
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// sessionController is signing in and out of the panel.
type sessionController struct {
	auth     auth.Authenticator
	accounts accounts.Service
	sessions sessions.Store
	log      *slog.Logger
}

func (s *sessionController) Register(g Groups) {
	g.Public.POST(sessionRoute, s.login)
	g.Public.DELETE(sessionRoute, s.logout)
	g.Session.GET(sessionRoute, s.current)
}

// login checks the password through the Authenticator — so the panel
// shares the lockout of every other protocol — and starts a fresh session.
func (s *sessionController) login(c *gin.Context) {
	var req credentialsRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, s.log, err)
		return
	}
	p, err := s.auth.Password(c.Request.Context(), req.Name, req.Password, c.RemoteIP())
	if errors.Is(err, auth.ErrDenied) {
		err = ErrSignIn
	}
	if err != nil {
		writeError(c, s.log, err)
		return
	}
	if err := startSession(c, s.sessions, p.User); err != nil {
		writeError(c, s.log, err)
		return
	}
	writeJSON(c, http.StatusOK, toSession(p))
}

// logout ends the session the request carries, if any.
func (s *sessionController) logout(c *gin.Context) {
	if t := presentedToken(c); t != "" {
		s.sessions.Delete(t)
	}
	clearSessionCookie(c)
	writeOK(c)
}

func (s *sessionController) current(c *gin.Context) {
	writeJSON(c, http.StatusOK, toSession(principalOf(c)))
}
