package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
)

// dashboardController is the start page: every user sees their own
// shares; an administrator also sees the drives, protocols and share count.
type dashboardController struct {
	drives    drives.Service
	protocols protocols.Service
	status    StatusSource
	shares    sharecfg.Service
	files     files.Service
	log       *slog.Logger
}

func (d *dashboardController) Register(g Groups) {
	g.Session.GET("/api/dashboard", d.show)
}

func (d *dashboardController) show(c *gin.Context) {
	who := principalOf(c)
	views, err := d.files.Shares(c.Request.Context(), who)
	if err != nil {
		writeError(c, d.log, err)
		return
	}
	out := dashboardResponse{sessionResponse: toSession(who), MyShares: toFileShares(views),
		Drives: []driveResponse{}, Protocols: []protocolResponse{}}
	if who.Admin {
		d.addAdminView(&out)
	}
	writeJSON(c, http.StatusOK, out)
}

// addAdminView fills in what only an administrator sees. A drive list that
// cannot be read leaves the drives empty rather than failing the page.
func (d *dashboardController) addAdminView(out *dashboardResponse) {
	if list, err := d.drives.List(); err == nil {
		out.Drives = toDrives(list)
	}
	out.Protocols = toProtocols(d.protocols.Settings(), d.status.Status())
	out.ShareCount = len(d.shares.List())
}
