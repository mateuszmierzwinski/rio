package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// protocolsController is the administrators' protocol settings.
type protocolsController struct {
	protocols protocols.Service
	status    StatusSource
	log       *slog.Logger
}

func (p *protocolsController) Register(g Groups) {
	g.Admin.GET("/api/protocols", p.list)
	g.Admin.PUT("/api/protocols/:proto", p.set)
}

func (p *protocolsController) list(c *gin.Context) {
	writeJSON(c, http.StatusOK, protocolsResponse{Protocols: toProtocols(p.protocols.Settings(), p.status.Status())})
}

// set stores one protocol's settings; the supervisor restarts it if needed.
func (p *protocolsController) set(c *gin.Context) {
	var req protocolSettings
	if err := readJSON(c, &req); err != nil {
		writeError(c, p.log, err)
		return
	}
	cfg := config.ProtocolConfig{Enabled: req.Enabled, Port: req.Port, PassiveMin: req.PassiveMin,
		PassiveMax: req.PassiveMax, PublicHost: req.PublicHost, Region: req.Region}
	if err := p.protocols.Set(shares.Protocol(c.Param("proto")), cfg); err != nil {
		writeError(c, p.log, err)
		return
	}
	writeOK(c)
}
