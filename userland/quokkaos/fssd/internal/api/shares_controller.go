package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
)

// sharesController is the administrators' share configuration.
type sharesController struct {
	shares sharecfg.Service
	log    *slog.Logger
}

func (s *sharesController) Register(g Groups) {
	g.Admin.GET("/api/shares", s.list)
	g.Admin.POST("/api/shares", s.create)
	g.Admin.PUT("/api/shares/:name", s.update)
	g.Admin.DELETE("/api/shares/:name", s.remove)
	g.Admin.PUT("/api/boot", s.setBoot)
}

func (s *sharesController) list(c *gin.Context) {
	writeJSON(c, http.StatusOK, toShares(s.shares.List(), s.shares.BootShare()))
}

func (s *sharesController) create(c *gin.Context) {
	var req shareBody
	if err := readJSON(c, &req); err != nil {
		writeError(c, s.log, err)
		return
	}
	if err := s.shares.Create(shareFromBody(req)); err != nil {
		writeError(c, s.log, err)
		return
	}
	writeJSON(c, http.StatusCreated, okResponse{OK: true})
}

func (s *sharesController) update(c *gin.Context) {
	var req shareBody
	if err := readJSON(c, &req); err != nil {
		writeError(c, s.log, err)
		return
	}
	if err := s.shares.Update(c.Param("name"), shareFromBody(req)); err != nil {
		writeError(c, s.log, err)
		return
	}
	writeOK(c)
}

func (s *sharesController) remove(c *gin.Context) {
	if err := s.shares.Delete(c.Param("name")); err != nil {
		writeError(c, s.log, err)
		return
	}
	writeOK(c)
}

func (s *sharesController) setBoot(c *gin.Context) {
	var req bootRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, s.log, err)
		return
	}
	if err := s.shares.SetBootShare(req.Share); err != nil {
		writeError(c, s.log, err)
		return
	}
	writeOK(c)
}
