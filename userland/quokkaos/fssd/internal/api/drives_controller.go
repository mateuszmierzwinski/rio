package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
)

// drivesController is the administrators' drive management.
type drivesController struct {
	drives drives.Service
	shares sharecfg.Service
	log    *slog.Logger
}

func (d *drivesController) Register(g Groups) {
	g.Admin.GET("/api/drives", d.list)
	g.Admin.POST("/api/drives/:id/mount", d.mount)
	g.Admin.POST("/api/drives/:id/unmount", d.unmount)
	g.Admin.PUT("/api/drives/:id/automount", d.automount)
	g.Admin.GET("/api/drives/:id/dirs", d.dirs)
}

func (d *drivesController) list(c *gin.Context) {
	list, err := d.drives.List()
	if err != nil {
		writeError(c, d.log, err)
		return
	}
	writeJSON(c, http.StatusOK, drivesResponse{Drives: toDrives(list)})
}

func (d *drivesController) mount(c *gin.Context) {
	var req mountRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, d.log, err)
		return
	}
	if err := d.drives.Mount(c.Param("id"), req.ReadOnly); err != nil {
		writeError(c, d.log, err)
		return
	}
	writeOK(c)
}

func (d *drivesController) unmount(c *gin.Context) {
	if err := d.drives.Unmount(c.Param("id")); err != nil {
		writeError(c, d.log, err)
		return
	}
	writeOK(c)
}

func (d *drivesController) automount(c *gin.Context) {
	var req automountRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, d.log, err)
		return
	}
	if err := d.drives.SetAutomount(c.Param("id"), req.Automount, req.ReadOnly); err != nil {
		writeError(c, d.log, err)
		return
	}
	writeOK(c)
}

// dirs lists a mounted drive's subdirectories for the share picker.
func (d *drivesController) dirs(c *gin.Context) {
	list, err := d.shares.Dirs(c.Param("id"), c.Query("path"))
	if err != nil {
		writeError(c, d.log, err)
		return
	}
	writeJSON(c, http.StatusOK, dirsResponse{Dirs: list})
}
