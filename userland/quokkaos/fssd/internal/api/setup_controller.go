package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// setupController is the first-run setup: creating the first administrator.
type setupController struct {
	accounts accounts.Service
	sessions sessions.Store
	log      *slog.Logger
}

func (s *setupController) Register(g Groups) {
	g.Public.GET("/api/setup", s.status)
	g.Public.POST("/api/setup", s.create)
}

// status tells the login page whether to show setup instead.
func (s *setupController) status(c *gin.Context) {
	writeJSON(c, http.StatusOK, setupStatusResponse{Needed: s.accounts.NeedsSetup()})
}

// create makes the first administrator and signs them in. Once any
// administrator exists it answers 409 whatever it is sent: setup is one-shot.
func (s *setupController) create(c *gin.Context) {
	var req credentialsRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, s.log, err)
		return
	}
	created, err := s.accounts.Setup(req.Name, req.Password)
	if err != nil {
		writeError(c, s.log, err)
		return
	}
	p := auth.Principal{User: created.User.Name, Admin: true}
	if err := startSession(c, s.sessions, p.User); err != nil {
		writeError(c, s.log, err)
		return
	}
	s.log.Info("first administrator created", "user", p.User)
	writeJSON(c, http.StatusCreated, setupResponse{sessionResponse: toSession(p), S3: toS3(created.S3)})
}

// startSession ends any session the request carried (so a token planted
// before sign-in is never promoted: session fixation) and starts a new one.
func startSession(c *gin.Context, store sessions.Store, user string) error {
	if old := presentedToken(c); old != "" {
		store.Delete(old)
	}
	token, err := store.Create(user)
	if err != nil {
		return err
	}
	setSessionCookie(c, token)
	return nil
}
